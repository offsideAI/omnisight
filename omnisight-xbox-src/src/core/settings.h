// Player settings, persisted as a small key=value text file.
#pragma once

#include <string>

#include "core/input.h"
#include "core/layers.h"
#include "render/scene.h"

namespace omni {

struct Settings {
  // Accessibility
  float textScale = 1.0f;        // 1.0 .. 2.0
  bool highContrast = false;
  bool narration = false;        // screen narration (text to speech)
  bool reduceMotion = false;
  // Controls
  bool invertTiltY = false;
  bool swapSticks = false;
  float sensitivity = 1.0f;      // 0.25 .. 2.0
  // Display
  float safeArea = 0.05f;        // margin on each edge as a fraction of the screen, 0 .. 0.10
  bool showHints = true;
  bool showLabels = true;
  VisualStyle style = VisualStyle::Normal;
  // Data
  SatelliteSet satelliteSet = SatelliteSet::Essentials;
  bool layerEnabled[static_cast<int>(LayerId::Count)] = {true, false, true, true, false, false, false};
  bool firstRunDone = false;

  InputSettings input() const {
    InputSettings s;
    s.invertTiltY = invertTiltY;
    s.swapSticks = swapSticks;
    s.sensitivity = sensitivity;
    return s;
  }

  /** Parse the text form; unknown keys are ignored and bad values keep their defaults. */
  void parse(const std::string& text);
  std::string serialize() const;

  bool load(const std::string& path);
  bool save(const std::string& path) const;
};

const char* visualStyleName(VisualStyle style);
const char* layerKey(LayerId id);

}  // namespace omni
