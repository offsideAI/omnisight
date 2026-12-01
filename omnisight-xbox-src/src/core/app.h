// The application: one object a host creates, feeds controller state to every
// frame, and asks for a FrameScene. Everything in here is portable; the host
// supplies the renderer and the platform services.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/atlas.h"
#include "core/camera.h"
#include "core/draw2d.h"
#include "core/globe.h"
#include "core/input.h"
#include "core/layers.h"
#include "core/menu.h"
#include "core/services.h"
#include "core/settings.h"
#include "render/scene.h"

namespace omni {

struct AppServices {
  IRenderer* renderer = nullptr;
  IHttpClient* http = nullptr;
  INarrator* narrator = nullptr;    // may be null: narration is then silently unavailable
  ITextInput* textInput = nullptr;  // may be null: search offers only the suggested places
  DeviceProfile profile;
  StoragePaths paths;
  /** The platform's own high-contrast preference, used as the default on first run. */
  bool systemHighContrast = false;
};

enum class Screen { Globe, Welcome, Layers, Search, Settings, Help, About };

/** A selectable thing currently on screen. */
struct ScreenContact {
  int layer = 0;
  uint32_t index = 0;
  float sx = 0, sy = 0;  // output pixels
};

class App {
 public:
  explicit App(const AppServices& services);
  ~App();
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  /** Load fonts, data packs and settings. Returns false (with `error`) when packaged assets are missing. */
  bool initialize(std::string* error);

  /** The output size changed (or is being set for the first time). */
  void resize(int width, int height);

  /**
   * Advance one frame.
   * @param dtSeconds  time since the previous frame, clamped internally
   * @param pad        the active controller's state
   * @param unixMs     wall clock, UTC
   */
  void update(double dtSeconds, const GamepadState& pad, int64_t unixMs);

  /** Fill `scene` with everything to draw for the state `update` left. */
  void buildFrame(FrameScene* scene);

  /** The title is being suspended: persist what must survive. */
  void onSuspend();

  /** True while imagery, data or a camera flight is still settling. Tests wait on this. */
  bool busy() const;

  // ---- Inspection, for hosts and tests -------------------------------------------
  Screen screen() const { return screen_; }
  const Settings& settings() const { return settings_; }
  const GlobeCamera& camera() const { return camera_; }
  GlobeCamera& camera() { return camera_; }
  const GlobeTiles& globe() const { return *globe_; }
  Layer& layer(LayerId id) { return *layers_[static_cast<size_t>(id)]; }
  const Layer& layer(LayerId id) const { return *layers_[static_cast<size_t>(id)]; }
  const std::vector<ScreenContact>& contacts() const { return contacts_; }
  /** The selected entity, or null. Valid until the next `update`. */
  const Entity* selected() const;
  bool following() const { return following_; }
  const std::string& toast() const { return toastText_; }
  const Menu& menu() const { return menu_; }
  const MenuState& menuState() const { return menuState_; }
  /** Everything narrated so far, newest last (kept even when narration is off, for tests). */
  const std::vector<std::string>& narrationLog() const { return narrationLog_; }
  const std::string& searchQuery() const { return searchQuery_; }
  /** Set the search text as if the player had typed it. */
  void setSearchQuery(const std::string& query);

 private:
  // Flow
  void openScreen(Screen screen);
  void closeToGlobe();
  void updateGlobeInput(const InputFrame& input, double dt);
  void rebuildMenu();
  Menu buildWelcomeMenu();
  Menu buildLayersMenu();
  Menu buildSearchMenu();
  Menu buildSettingsMenu();
  Menu buildHelpMenu();
  Menu buildAboutMenu();
  // Selection
  void selectNearestToReticle();
  void cycleContact(int direction);
  void select(int layer, uint32_t index, bool announce);
  void deselect();
  void flyToSelected();
  void resolveSelection();
  // Output
  void say(const std::string& text, bool interrupt = true, bool force = false);
  void showToast(const std::string& text, bool narrate = true);
  void settingsChanged(bool rebakeAtlas);
  bool rebuildAtlas();
  void applyLayerSettings();
  // Frame building
  void emitStars(const ViewState& view, FrameScene* scene);
  void emitEntities(const ViewState& view, FrameScene* scene);
  void emitSelection(const ViewState& view, FrameScene* scene);
  void drawHud(DrawList& dl, const ViewState& view);
  void drawLabels(DrawList& dl, const ViewState& view);
  void drawCard(DrawList& dl);
  /** Draws the button hints and returns the width they took, in virtual units. */
  float drawHints(DrawList& dl);
  LayerContext layerContext() const;
  Theme theme() const { return settings_.highContrast ? Theme::highContrast() : Theme::standard(); }
  float uiScale() const { return static_cast<float>(height_) / 1080.0f; }

  AppServices services_;
  Settings settings_;

  // Destruction order matters: components that start async work are declared
  // after the queue and the job system, so they are destroyed first.
  MainQueue mainQueue_;
  std::unique_ptr<JobSystem> jobs_;
  std::unique_ptr<GlobeTiles> globe_;
  std::vector<std::unique_ptr<Layer>> layers_;
  Gazetteer gazetteer_;

  std::vector<uint8_t> regularFont_, boldFont_;
  Atlas atlas_;
  TextureId atlasTexture_ = 0;
  float atlasTextScale_ = 0, atlasPixelScale_ = 0;

  int width_ = 1920, height_ = 1080;
  GlobeCamera camera_;
  InputMapper inputMapper_;
  double appSeconds_ = 0;
  int64_t nowMs_ = 0;
  bool hadController_ = false;

  Screen screen_ = Screen::Globe;
  Menu menu_;
  MenuState menuState_;
  std::string pendingValueAnnouncement_;  // id of a row whose new value should be read out

  // Selection: remembered by layer and entity id so it survives data refreshes.
  bool hasSelection_ = false;
  LayerId selectedLayer_ = LayerId::Flights;
  std::string selectedId_;
  std::string selectedTitle_;
  int selectedIndex_ = -1;  // index into that layer's entities this frame, or -1
  bool following_ = false;
  std::vector<Field> cardFields_;
  std::vector<Vec3d> orbit_;
  double orbitComputedAt_ = -1e9;

  std::vector<ScreenContact> contacts_;
  std::vector<Vec3d> stars_;
  std::vector<float> starSizes_;

  std::string searchQuery_;
  std::vector<const City*> searchResults_;
  std::string locality_;
  double localityAt_ = -1e9;

  std::string toastText_;
  double toastUntil_ = 0;
  std::vector<std::string> narrationLog_;
  double fpsSmoothed_ = 0;
  float hintsWidth_ = 0;  // this frame, so the attribution line can stop short of it
};

}  // namespace omni
