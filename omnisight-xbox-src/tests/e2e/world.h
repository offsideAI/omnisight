// A canned world for the end-to-end tests: every provider the client talks to,
// answered from deterministic fixtures.
#pragma once

#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

#include "core/fileio.h"
#include "core/geo.h"
#include "core/strings.h"
#include "platform/headless/headless.h"

namespace e2e {

using namespace omni;

/** `count` aircraft spiralling out from a point; the first is 400 m from it. */
inline std::string adsbBody(double latDeg, double lonDeg, int count, const char* prefix = "TEST") {
  std::string body = "{\"ac\":[";
  for (int i = 0; i < count; ++i) {
    const LatLon p = destinationPoint(latDeg * kDegToRad, lonDeg * kDegToRad, i * 37.0 * kDegToRad, 400.0 + i * 7000.0);
    if (i) body += ",";
    body += strFormat(
        "{\"hex\":\"%06x\",\"flight\":\"%s%03d \",\"r\":\"G-T%03d\",\"t\":\"A320\",\"lat\":%.6f,\"lon\":%.6f,"
        "\"alt_baro\":%d,\"gs\":%d,\"track\":%d,\"baro_rate\":0,\"squawk\":\"%s\",\"seen_pos\":0.5}",
        0xA00000 + i, prefix, i, i, p.lat * kRadToDeg, p.lon * kRadToDeg, 3000 + i * 900, 180 + i * 6, (i * 40) % 360,
        i == 3 ? "7700" : "1000");
  }
  return body + "],\"now\":1}";
}

inline std::string quakeBody(int64_t nowMs) {
  struct Q {
    const char* id;
    double mag, lon, lat, depth;
    const char* place;
  };
  static const Q kQuakes[] = {
      {"q1", 6.4, 142.4, 38.3, 35.0, "80 km E of Sendai, Japan"},
      {"q2", 4.8, -122.3, 37.8, 9.0, "5 km N of Oakland, CA"},
      {"q3", 2.1, 2.50, 48.90, 4.0, "12 km E of Paris, France"},
      {"q4", 5.2, -70.6, -33.4, 60.0, "Santiago, Chile"},
  };
  std::string body = "{\"type\":\"FeatureCollection\",\"features\":[";
  int i = 0;
  for (const Q& q : kQuakes) {
    if (i++) body += ",";
    body += strFormat("{\"id\":\"%s\",\"properties\":{\"mag\":%.1f,\"place\":\"%s\",\"time\":%lld,\"url\":\"https://example.invalid/%s\"},"
                      "\"geometry\":{\"type\":\"Point\",\"coordinates\":[%.3f,%.3f,%.1f]}}",
                      q.id, q.mag, q.place, static_cast<long long>(nowMs - i * 3600000LL), q.id, q.lon, q.lat, q.depth);
  }
  return body + "]}";
}

struct HostConfig {
  int width = 1280, height = 720;
  int workerThreads = 0;
  bool providers = true;       // install the canned providers
  bool keepScratch = false;    // reuse settings and cache from an earlier host of the same name
};

/** A host with a private scratch directory under the test output folder. */
inline std::unique_ptr<HeadlessHost> makeHost(const std::string& name, const HostConfig& config = {}) {
  HeadlessOptions options;
  options.width = config.width;
  options.height = config.height;
  options.workerThreads = config.workerThreads;
  options.assetsDir = OMNISIGHT_ASSETS_DIR;
  options.scratchDir = std::string(OMNISIGHT_OUTPUT_DIR) + "/scratch/" + name;
  if (!config.keepScratch) {
    std::error_code ec;
    std::filesystem::remove_all(options.scratchDir, ec);
  }
  auto host = std::make_unique<HeadlessHost>(options);
  if (config.providers) {
    HeadlessHost* raw = host.get();
    host->http.addHandler([raw](const std::string& url, HttpResponse* response) {
      if (url.find("/v2/mil") != std::string::npos) {
        response->status = 200;
        response->body = adsbBody(50.0, 8.0, 6, "MIL");
        return true;
      }
      double lat = 0, lon = 0;
      const size_t at = url.find("/v2/lat/");
      if (at != std::string::npos && std::sscanf(url.c_str() + at, "/v2/lat/%lf/lon/%lf/", &lat, &lon) == 2) {
        response->status = 200;
        response->body = adsbBody(lat, lon, 40);
        return true;
      }
      if (url.find("earthquake.usgs.gov") != std::string::npos) {
        response->status = 200;
        response->body = quakeBody(raw->clockMs);
        return true;
      }
      if (url.find("celestrak.org") != std::string::npos) {
        const bool stations = url.find("GROUP=stations") != std::string::npos;
        response->status = 200;
        readFile(std::string(OMNISIGHT_FIXTURES_DIR) + "/tle/" + (stations ? "stations" : "gps-ops") + ".tle", &response->body);
        return true;
      }
      return false;
    });
  }
  return host;
}

inline std::string shot(const std::string& name) {
  return std::string(OMNISIGHT_OUTPUT_DIR) + "/" + name + ".png";
}

/** Dismiss the first-run screen the way a player in a hurry would. */
inline void skipWelcome(HeadlessHost& host) {
  // One idle frame first: a button already down on the very first frame is
  // deliberately not treated as a press.
  host.frames(1);
  if (host.app().screen() == Screen::Welcome) host.press(kButtonB);
}

/** Move menu focus to the row with this id by pressing D-pad down; false if it is not there. */
inline bool focusRow(HeadlessHost& host, const std::string& id) {
  const size_t rows = host.app().menu().items.size();
  for (size_t i = 0; i <= rows; ++i) {
    if (host.app().menuState().focusedId() == id) return true;
    // The first row is focused implicitly before any navigation.
    if (host.app().menuState().focusedId().empty() && !host.app().menu().items.empty() && host.app().menu().items[0].id == id) return true;
    host.press(kButtonDDown);
  }
  return host.app().menuState().focusedId() == id;
}

/** Jump the camera somewhere without animation. */
inline void lookAt(HeadlessHost& host, double latDeg, double lonDeg, double range, double tiltDeg = 0, double headingDeg = 0) {
  CameraPose pose;
  pose.lat = latDeg * kDegToRad;
  pose.lon = lonDeg * kDegToRad;
  pose.range = range;
  pose.tilt = tiltDeg * kDegToRad;
  pose.heading = headingDeg * kDegToRad;
  host.app().camera().setPose(pose);
}

/** Every UI vertex of the last built frame lies on screen. */
inline bool uiWithinScreen(const HeadlessHost& host, float* worst = nullptr) {
  float overflow = 0;
  for (const UiVertex& v : host.scene.uiVertices) {
    overflow = std::max(overflow, -v.x);
    overflow = std::max(overflow, -v.y);
    overflow = std::max(overflow, v.x - static_cast<float>(host.scene.width));
    overflow = std::max(overflow, v.y - static_cast<float>(host.scene.height));
  }
  if (worst) *worst = overflow;
  return overflow <= 0.51f;
}

}  // namespace e2e
