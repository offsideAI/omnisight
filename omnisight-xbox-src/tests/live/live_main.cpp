// Live smoke test: the real application against the real public services
// (Esri imagery, adsb.lol, CelesTrak, USGS) through libcurl, rendered by the
// software renderer. It needs the internet, so it is not part of `ctest`; run
// it by hand:
//
//   build/mac/tests/omnisight_live [output-directory]
//
// It prints what each provider returned, writes screenshots, and exits
// non-zero when imagery or a keyless provider could not be reached.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <thread>

#include "platform/common/http_curl.h"
#include "platform/headless/headless.h"

using namespace omni;

namespace {

int64_t nowUnixMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

/** Run frames in real time until the app is quiet, or the timeout passes. */
bool settleLive(HeadlessHost& host, double timeoutSeconds) {
  const auto start = std::chrono::steady_clock::now();
  auto last = start;
  int quiet = 0;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
    const auto now = std::chrono::steady_clock::now();
    const double dt = std::chrono::duration<double>(now - last).count();
    last = now;
    host.clockMs = nowUnixMs() - static_cast<int64_t>(dt * 1000.0 + 0.5);  // frame() adds dt back
    host.frame(HeadlessHost::connectedPad(), dt);
    quiet = host.app().busy() ? 0 : quiet + 1;
    if (quiet > 20) return true;
    if (std::chrono::duration<double>(now - start).count() > timeoutSeconds) return false;
  }
}

void look(HeadlessHost& host, double latDeg, double lonDeg, double range, double tiltDeg) {
  CameraPose pose;
  pose.lat = latDeg * kDegToRad;
  pose.lon = lonDeg * kDegToRad;
  pose.range = range;
  pose.tilt = tiltDeg * kDegToRad;
  host.app().camera().setPose(pose);
}

}  // namespace

int main(int argc, char** argv) {
  const std::string out = argc > 1 ? argv[1] : std::string(OMNISIGHT_OUTPUT_DIR) + "/live";
  std::filesystem::create_directories(out);

  CurlHttpClient http(8);
  HeadlessOptions options;
  options.width = 1920;
  options.height = 1080;
  options.assetsDir = OMNISIGHT_ASSETS_DIR;
  options.scratchDir = out + "/scratch";
  options.workerThreads = 4;
  options.startUnixMs = nowUnixMs();
  options.syntheticTiles = false;
  options.http = &http;
  std::filesystem::remove(options.scratchDir + "/settings.cfg");

  int failures = 0;
  const auto expect = [&failures](bool ok, const char* what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
  };

  {
    HeadlessHost host(options);
    std::string error;
    if (!host.start(&error)) {
      std::printf("start failed: %s\n", error.c_str());
      return 2;
    }
    host.frames(1);
    host.press(kButtonB);  // dismiss the welcome screen

    std::printf("Whole Earth\n");
    const bool settled = settleLive(host, 45.0);
    host.screenshot(out + "/live_01_whole_earth.png");
    const GlobeStats whole = host.app().globe().stats();
    std::printf("  tiles drawn %d, with own image %d, failed %d\n", whole.drawn, whole.withOwnImage, whole.failed);
    expect(settled, "reached a quiet state within 45 s");
    expect(whole.drawn > 0 && whole.withOwnImage == whole.drawn, "every visible imagery tile loaded (Esri World Imagery)");
    for (LayerId id : {LayerId::Satellites, LayerId::Earthquakes}) {
      const Layer& layer = host.app().layer(id);
      std::printf("  %-12s %s\n", layer.name().c_str(), layer.status().c_str());
    }
    expect(host.app().layer(LayerId::Satellites).entities().size() > 50, "satellites loaded and propagated (CelesTrak)");
    expect(host.app().layer(LayerId::Earthquakes).health() == LayerHealth::Live, "earthquake feed loaded (USGS)");

    std::printf("London, regional\n");
    look(host, 51.47, -0.45, 180000.0, 45.0);
    expect(settleLive(host, 45.0), "reached a quiet state within 45 s");
    host.press(kButtonA);
    host.frames(2);
    host.screenshot(out + "/live_02_london_flights.png");
    const Layer& flights = host.app().layer(LayerId::Flights);
    std::printf("  %-12s %s\n", flights.name().c_str(), flights.status().c_str());
    expect(flights.health() == LayerHealth::Live && !flights.entities().empty(), "live aircraft around the view (adsb.lol)");
    const GlobeStats regional = host.app().globe().stats();
    expect(regional.withOwnImage == regional.drawn, "regional imagery loaded");
    if (const Entity* selected = host.app().selected()) std::printf("  selected: %s (%s)\n", selected->title.c_str(), selected->subtitle.c_str());

    std::printf("Street level\n");
    look(host, 48.8584, 2.2945, 900.0, 55.0);  // the Eiffel Tower
    expect(settleLive(host, 45.0), "reached a quiet state within 45 s");
    host.screenshot(out + "/live_03_paris_street_level.png");
    int deepest = 0;
    for (const TileId& id : host.app().globe().selected()) deepest = std::max<int>(deepest, id.z);
    std::printf("  deepest imagery level %d\n", deepest);
    expect(deepest >= 16, "street-level imagery levels were requested and drawn");

    std::printf("ISS\n");
    const Layer& sats = host.app().layer(LayerId::Satellites);
    for (const Entity& e : sats.entities()) {
      if (e.title.rfind("ISS", 0) != 0) continue;
      const LatLon at = ecefToGeodetic(e.ecef);
      std::printf("  %s is over %.2f, %.2f at %.0f km\n", e.title.c_str(), at.lat * kRadToDeg, at.lon * kRadToDeg, at.height / 1000.0);
      expect(at.height > 370000.0 && at.height < 460000.0, "the ISS is at station altitude");
      look(host, at.lat * kRadToDeg, at.lon * kRadToDeg, 4.0e6, 0.0);
      settleLive(host, 30.0);
      host.press(kButtonA);
      host.frames(3);
      host.screenshot(out + "/live_04_iss.png");
      break;
    }
  }

  // A second launch reads imagery and orbital elements back from the disk cache.
  {
    HeadlessHost host(options);
    std::string error;
    host.start(&error);
    host.frames(1);
    const auto start = std::chrono::steady_clock::now();
    settleLive(host, 30.0);
    std::printf("Warm start settled in %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
  }

  std::printf("\n%s (%d problem%s). Screenshots: %s\n", failures ? "LIVE SMOKE FAILED" : "LIVE SMOKE PASSED", failures,
              failures == 1 ? "" : "s", out.c_str());
  return failures ? 1 : 0;
}
