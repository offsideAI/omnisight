#include "core/settings.h"

#include <cmath>
#include <cstdlib>

#include "core/fileio.h"
#include "core/strings.h"

namespace omni {

const char* visualStyleName(VisualStyle style) {
  switch (style) {
    case VisualStyle::Normal: return "Normal";
    case VisualStyle::NightVision: return "Night vision";
    case VisualStyle::Thermal: return "Thermal";
    case VisualStyle::Noir: return "Noir";
    default: return "Normal";
  }
}

const char* layerKey(LayerId id) {
  switch (id) {
    case LayerId::Flights: return "flights";
    case LayerId::Military: return "military";
    case LayerId::Satellites: return "satellites";
    case LayerId::Earthquakes: return "earthquakes";
    case LayerId::Airports: return "airports";
    case LayerId::Datacenters: return "datacenters";
    case LayerId::Dams: return "dams";
    default: return "";
  }
}

void Settings::parse(const std::string& text) {
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    const std::string line = trimCopy(text.substr(start, end - start));
    start = end + 1;
    const size_t eq = line.find('=');
    if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
    const std::string key = trimCopy(line.substr(0, eq));
    const std::string value = trimCopy(line.substr(eq + 1));
    const bool flag = value == "1" || value == "true";
    double number = std::strtod(value.c_str(), nullptr);
    // "nan" and "inf" parse as numbers but survive clamping; a hand-edited or
    // corrupted file must not be able to produce an unusable setting.
    const bool numeric = std::isfinite(number);
    if (!numeric) number = 0.0;

    if (key == "textScale" && numeric) textScale = clampValue(static_cast<float>(number), 1.0f, 2.0f);
    else if (key == "highContrast") highContrast = flag;
    else if (key == "narration") narration = flag;
    else if (key == "reduceMotion") reduceMotion = flag;
    else if (key == "invertTiltY") invertTiltY = flag;
    else if (key == "swapSticks") swapSticks = flag;
    else if (key == "sensitivity" && numeric) sensitivity = clampValue(static_cast<float>(number), 0.25f, 2.0f);
    else if (key == "safeArea" && numeric) safeArea = clampValue(static_cast<float>(number), 0.0f, 0.10f);
    else if (key == "showHints") showHints = flag;
    else if (key == "showLabels") showLabels = flag;
    else if (key == "style") style = static_cast<VisualStyle>(clampValue(static_cast<int>(number), 0, static_cast<int>(VisualStyle::Count) - 1));
    else if (key == "satelliteSet") satelliteSet = static_cast<SatelliteSet>(clampValue(static_cast<int>(number), 0, static_cast<int>(SatelliteSet::Count) - 1));
    else if (key == "firstRunDone") firstRunDone = flag;
    else if (key.rfind("layer.", 0) == 0) {
      for (int i = 0; i < static_cast<int>(LayerId::Count); ++i) {
        if (key.substr(6) == layerKey(static_cast<LayerId>(i))) layerEnabled[i] = flag;
      }
    }
  }
}

std::string Settings::serialize() const {
  std::string out = "# Omnisight settings\n";
  const auto flag = [&out](const char* key, bool value) { out += std::string(key) + "=" + (value ? "1" : "0") + "\n"; };
  out += strFormat("textScale=%.2f\n", textScale);
  flag("highContrast", highContrast);
  flag("narration", narration);
  flag("reduceMotion", reduceMotion);
  flag("invertTiltY", invertTiltY);
  flag("swapSticks", swapSticks);
  out += strFormat("sensitivity=%.2f\n", sensitivity);
  out += strFormat("safeArea=%.3f\n", safeArea);
  flag("showHints", showHints);
  flag("showLabels", showLabels);
  out += strFormat("style=%d\n", static_cast<int>(style));
  out += strFormat("satelliteSet=%d\n", static_cast<int>(satelliteSet));
  flag("firstRunDone", firstRunDone);
  for (int i = 0; i < static_cast<int>(LayerId::Count); ++i) {
    flag((std::string("layer.") + layerKey(static_cast<LayerId>(i))).c_str(), layerEnabled[i]);
  }
  return out;
}

bool Settings::load(const std::string& path) {
  std::string text;
  if (path.empty() || !readFile(path, &text)) return false;
  parse(text);
  return true;
}

bool Settings::save(const std::string& path) const {
  return !path.empty() && writeFile(path, serialize());
}

}  // namespace omni
