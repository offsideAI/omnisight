// CPU cost of a frame's portable work (App::update + App::buildFrame), with
// the renderer stubbed out, under loads far above a normal session:
// thousands of aircraft and every active satellite. Not part of ctest; run
//
//   build/mac/tests/omnisight_bench
//
// and read the milliseconds against the 16.7 ms a 60 Hz frame allows.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <numeric>

#include "../e2e/world.h"

using namespace omni;
using namespace e2e;

namespace {

/** `count` valid element sets spread over inclinations and planes, derived from a real one. */
std::string syntheticCatalog(int count) {
  std::string iss;
  readFile(std::string(OMNISIGHT_FIXTURES_DIR) + "/tle/stations.tle", &iss);
  const size_t l1 = iss.find('\n') + 1, l2 = iss.find('\n', l1) + 1;
  const std::string line1 = iss.substr(l1, 69), line2 = iss.substr(l2, 69);
  const auto checksum = [](std::string& line) {
    int sum = 0;
    for (size_t i = 0; i < 68; ++i) {
      if (line[i] >= '0' && line[i] <= '9') sum += line[i] - '0';
      else if (line[i] == '-') sum += 1;
    }
    line[68] = static_cast<char>('0' + sum % 10);
  };
  std::string out;
  for (int i = 0; i < count; ++i) {
    std::string a = line1, b = line2;
    char field[16];
    std::snprintf(field, sizeof(field), "%05d", 30000 + i);
    a.replace(2, 5, field);
    b.replace(2, 5, field);
    std::snprintf(field, sizeof(field), "%8.4f", 30.0 + (i % 69));
    b.replace(8, 8, field);
    std::snprintf(field, sizeof(field), "%8.4f", std::fmod(i * 7.3, 360.0));
    b.replace(17, 8, field);
    std::snprintf(field, sizeof(field), "%8.4f", std::fmod(i * 13.7, 360.0));
    b.replace(43, 8, field);
    checksum(a);
    checksum(b);
    out += "SYNTH " + std::to_string(i) + "\n" + a + "\n" + b + "\n";
  }
  return out;
}

struct Result {
  double median = 0, p99 = 0, worst = 0;
};

Result measure(HeadlessHost& host, int frames) {
  std::vector<double> ms;
  ms.reserve(static_cast<size_t>(frames));
  GamepadState pad = HeadlessHost::connectedPad();
  pad.rx = 0.3f;  // keep the view turning so nothing is trivially cached
  for (int i = 0; i < frames; ++i) {
    const auto start = std::chrono::steady_clock::now();
    host.frame(pad);
    ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
  }
  std::sort(ms.begin(), ms.end());
  return {ms[ms.size() / 2], ms[ms.size() * 99 / 100], ms.back()};
}

}  // namespace

int main() {
  struct Case {
    const char* name;
    int aircraft;
    int satellites;
    double range;
    int width, height;
  };
  const Case cases[] = {
      {"Whole Earth, default layers, 1440p", 0, 0, 2.1e7, 2560, 1440},
      {"Regional, 3,000 aircraft, 4K", 3000, 0, 600000.0, 3840, 2160},
      {"Whole Earth, 10,000 satellites, 4K", 0, 10000, 2.1e7, 3840, 2160},
      {"Regional, 3,000 aircraft + 10,000 satellites, 4K", 3000, 10000, 2.5e6, 3840, 2160},
  };
  std::printf("%-52s %9s %9s %9s %9s %9s\n", "scenario", "median", "p99", "worst", "sprites", "ui tris");
  for (const Case& c : cases) {
    HostConfig config;
    config.width = c.width;
    config.height = c.height;
    config.workerThreads = 4;
    config.providers = false;
    auto host = makeHost("bench", config);
    HeadlessHost* raw = host.get();
    const std::string catalog = c.satellites ? syntheticCatalog(c.satellites) : std::string();
    const int aircraft = c.aircraft;
    host->http.addHandler([raw, catalog, aircraft](const std::string& url, HttpResponse* response) {
      response->status = 200;
      if (url.find("/v2/lat/") != std::string::npos) {
        // A dense cloud of traffic within 450 km of the view.
        std::string body = "{\"ac\":[";
        const CameraPose pose = raw->app().camera().pose();
        for (int i = 0; i < aircraft; ++i) {
          const LatLon p = destinationPoint(pose.lat, pose.lon, i * 2.39996, 150.0 * i);
          if (i) body += ",";
          body += strFormat("{\"hex\":\"%06x\",\"flight\":\"BNC%04d\",\"lat\":%.5f,\"lon\":%.5f,\"alt_baro\":%d,\"gs\":430,\"track\":%d}",
                            0x400000 + i, i, p.lat * kRadToDeg, p.lon * kRadToDeg, 2000 + (i % 38) * 1000, (i * 37) % 360);
        }
        response->body = body + "]}";
        return true;
      }
      if (url.find("celestrak.org") != std::string::npos) {
        if (catalog.empty()) readFile(std::string(OMNISIGHT_FIXTURES_DIR) + "/tle/stations.tle", &response->body);
        else response->body = catalog;
        return true;
      }
      if (url.find("usgs.gov") != std::string::npos) {
        response->body = quakeBody(raw->clockMs);
        return true;
      }
      return false;
    });
    Settings seed;
    seed.firstRunDone = true;
    if (c.satellites) seed.satelliteSet = SatelliteSet::AllActive;
    seed.save(std::string(OMNISIGHT_OUTPUT_DIR) + "/scratch/bench/settings.cfg");
    std::string error;
    if (!host->start(&error)) {
      std::printf("start failed: %s\n", error.c_str());
      return 1;
    }
    lookAt(*host, 48.8566, 2.3522, c.range, c.range < 1.0e6 ? 50.0 : 0.0);
    host->settle(20000);
    host->frames(120);  // warm caches
    const Result r = measure(*host, 600);
    std::printf("%-52s %7.2f ms %6.2f ms %6.2f ms %9zu %9zu\n", c.name, r.median, r.p99, r.worst, host->scene.sprites.size(),
                host->scene.uiIndices.size() / 3);
  }
  return 0;
}
