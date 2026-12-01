// Unit tests for the portable core: maths, geodesy, parsing, input and camera.
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "check.h"
#include "core/atlas.h"
#include "core/camera.h"
#include "core/fileio.h"
#include "core/geo.h"
#include "core/globe.h"
#include "core/input.h"
#include "core/json.h"
#include "core/layers.h"
#include "core/menu.h"
#include "core/orbit.h"
#include "core/settings.h"
#include "core/strings.h"
#include "core/timeutil.h"

using namespace omni;

namespace {

std::string slurp(const std::string& path) {
  std::string text;
  readFile(path, &text);
  return text;
}

}  // namespace

// ---- Geodesy -----------------------------------------------------------------------

TEST(geodetic_ecef_round_trip) {
  const double lats[] = {-89.9, -45.0, 0.0, 12.3456, 51.5074, 89.9};
  const double lons[] = {-179.9, -74.006, 0.0, 139.6503, 179.9};
  const double heights[] = {0.0, 10972.0, 420000.0, 35786000.0};
  for (double lat : lats) {
    for (double lon : lons) {
      for (double h : heights) {
        const Vec3d p = geodeticToEcef(lat * kDegToRad, lon * kDegToRad, h);
        const LatLon back = ecefToGeodetic(p);
        CHECK_NEAR(back.lat * kRadToDeg, lat, 1e-8);
        CHECK_NEAR(wrapPi(back.lon - lon * kDegToRad), 0.0, 1e-10);
        CHECK_NEAR(back.height, h, 1e-3);
      }
    }
  }
}

TEST(ecef_known_points) {
  // Equator / prime meridian sits on +X at the equatorial radius; the pole on +Z at the polar radius.
  const Vec3d origin = geodeticToEcef(0, 0, 0);
  CHECK_NEAR(origin.x, 6378137.0, 1e-6);
  CHECK_NEAR(origin.y, 0.0, 1e-6);
  const Vec3d pole = geodeticToEcef(kPi / 2, 0, 0);
  CHECK_NEAR(pole.z, 6356752.314245, 1e-3);
  const Vec3d east = geodeticToEcef(0, kPi / 2, 0);
  CHECK_NEAR(east.y, 6378137.0, 1e-6);
}

TEST(haversine_and_bearing) {
  // London to Paris is about 343.5 km on the mean sphere.
  const double d = haversineM(51.5074 * kDegToRad, -0.1278 * kDegToRad, 48.8566 * kDegToRad, 2.3522 * kDegToRad);
  CHECK_NEAR(d, 343556.0, 500.0);
  // Due east along the equator.
  CHECK_NEAR(initialBearing(0, 0, 0, 0.1) * kRadToDeg, 90.0, 1e-9);
  CHECK_NEAR(initialBearing(0, 0, 0.1, 0) * kRadToDeg, 0.0, 1e-9);
  // Going out and measuring back agree.
  const LatLon p = destinationPoint(40 * kDegToRad, -74 * kDegToRad, 60 * kDegToRad, 250000.0);
  CHECK_NEAR(haversineM(40 * kDegToRad, -74 * kDegToRad, p.lat, p.lon), 250000.0, 1e-3);
  CHECK_NEAR(initialBearing(40 * kDegToRad, -74 * kDegToRad, p.lat, p.lon) * kRadToDeg, 60.0, 1e-6);
}

TEST(great_circle_interpolation_endpoints_and_midpoint) {
  const LatLon a{10 * kDegToRad, 20 * kDegToRad, 0}, b{-30 * kDegToRad, 140 * kDegToRad, 0};
  const LatLon start = greatCircleInterpolate(a, b, 0.0), end = greatCircleInterpolate(a, b, 1.0);
  CHECK_NEAR(start.lat, a.lat, 1e-12);
  CHECK_NEAR(end.lon, b.lon, 1e-12);
  const LatLon mid = greatCircleInterpolate(a, b, 0.5);
  CHECK_NEAR(haversineM(a.lat, a.lon, mid.lat, mid.lon), haversineM(mid.lat, mid.lon, b.lat, b.lon), 1e-3);
}

TEST(earth_occlusion) {
  const Vec3d eye = geodeticToEcef(0, 0, 1.0e7);
  CHECK(!isOccludedByEarth(eye, geodeticToEcef(0, 0, 0)));                 // directly below
  CHECK(!isOccludedByEarth(eye, geodeticToEcef(30 * kDegToRad, 30 * kDegToRad, 0)));
  CHECK(isOccludedByEarth(eye, geodeticToEcef(0, kPi, 0)));                // the antipode
  CHECK(isOccludedByEarth(eye, geodeticToEcef(0, 120 * kDegToRad, 0)));
  // A satellite far above the antipode's horizon is visible past the limb.
  CHECK(!isOccludedByEarth(eye, geodeticToEcef(0, 100 * kDegToRad, 3.0e7)));
}

TEST(ray_ellipsoid_hits_subpoint) {
  const Vec3d eye = geodeticToEcef(20 * kDegToRad, 50 * kDegToRad, 5.0e6);
  Vec3d hit;
  CHECK(rayEllipsoid(eye, -eye, &hit));
  const LatLon at = ecefToGeodetic(hit);
  CHECK_NEAR(at.height, 0.0, 1e-3);
  CHECK(!rayEllipsoid(eye, eye, nullptr));  // pointing away
}

TEST(mercator_tiles) {
  const TileBounds world = tileBounds({0, 0, 0});
  CHECK_NEAR(world.west, -kPi, 1e-12);
  CHECK_NEAR(world.east, kPi, 1e-12);
  CHECK_NEAR(world.north, kMercatorMaxLat, 1e-9);
  CHECK_NEAR(world.south, -kMercatorMaxLat, 1e-9);
  CHECK_NEAR(latToMercatorY(0.0), 0.5, 1e-12);
  CHECK_NEAR(mercatorYToLat(latToMercatorY(0.7)), 0.7, 1e-12);
  // Paris at zoom 10 is the well-known tile 518/352.
  const TileId paris = tileContaining(48.8566 * kDegToRad, 2.3522 * kDegToRad, 10);
  CHECK_EQ(paris.x, 518u);
  CHECK_EQ(paris.y, 352u);
  // Children tile their parent exactly.
  const TileId parent{5, 17, 11};
  for (int i = 0; i < 4; ++i) CHECK(parent.child(i).parent() == parent);
  const TileBounds pb = tileBounds(parent), c0 = tileBounds(parent.child(0)), c3 = tileBounds(parent.child(3));
  CHECK_NEAR(c0.west, pb.west, 1e-12);
  CHECK_NEAR(c0.north, pb.north, 1e-12);
  CHECK_NEAR(c3.east, pb.east, 1e-12);
  CHECK_NEAR(c3.south, pb.south, 1e-12);
}

// ---- Time --------------------------------------------------------------------------

TEST(civil_time) {
  CHECK_EQ(unixMsFromCivil(1970, 1, 1), 0);
  CHECK_EQ(unixMsFromCivil(2026, 12, 1), 1796083200000LL);
  const CivilTime t = civilFromUnixMs(1796083200000LL + 3723000);
  CHECK_EQ(t.year, 2026);
  CHECK_EQ(t.month, 12);
  CHECK_EQ(t.day, 1);
  CHECK_EQ(t.hour, 1);
  CHECK_EQ(t.minute, 2);
  CHECK_EQ(t.second, 3);
  CHECK_EQ(formatUtc(1796083200000LL), std::string("2026-12-01 00:00:00Z"));
  // Leap day.
  CHECK_EQ(civilFromUnixMs(unixMsFromCivil(2028, 2, 29)).day, 29);
  CHECK_NEAR(unixMsToJulian(946728000000LL), 2451545.0, 1e-9);  // J2000.0
  CHECK_EQ(formatAge(10 * 3600000LL, 0), std::string("10 h ago"));
}

// ---- JSON --------------------------------------------------------------------------

TEST(json_parses_values) {
  JsonValue v;
  std::string error;
  CHECK(parseJson(R"({"a":[1,2.5,-3e2,true,false,null],"s":"hé\n\"x\"","o":{"k":"v"},"e":[]})", &v, &error));
  CHECK_EQ(v["a"].size(), 6u);
  CHECK_NEAR(v["a"][2].number(), -300.0, 0);
  CHECK(v["a"][3].boolean());
  CHECK(v["a"][5].isNull());
  CHECK_EQ(v["s"].string(), std::string("h\xC3\xA9\n\"x\""));
  CHECK_EQ(v["o"]["k"].string(), std::string("v"));
  CHECK(v["missing"]["deeper"].isNull());  // chained lookups on absent members are safe
  CHECK(parseJson(R"("🚀")", &v));
  CHECK_EQ(v.string(), std::string("\xF0\x9F\x9A\x80"));
}

TEST(json_rejects_malformed) {
  JsonValue v;
  std::string error;
  const char* bad[] = {"", "{", "[1,]", "{\"a\":}", "{\"a\" 1}", "tru", "\"unterminated", "[1 2]", "01x", "{} extra", "\"bad\\q\""};
  for (const char* text : bad) {
    CHECK_MSG(!parseJson(text, &v, &error), text);
    CHECK(v.isNull());
  }
  // Pathological nesting is refused rather than overflowing the stack.
  CHECK(!parseJson(std::string(5000, '['), &v, &error));
}

// ---- Orbits ------------------------------------------------------------------------

TEST(tle_parsing_and_checksum) {
  const std::string text = slurp(std::string(OMNISIGHT_FIXTURES_DIR) + "/tle/stations.tle");
  const std::vector<Satellite> sats = parseTleFile(text);
  CHECK(sats.size() >= 5);
  CHECK_EQ(sats[0].name, std::string("ISS (ZARYA)"));
  CHECK_EQ(sats[0].noradId, 25544);
  CHECK_NEAR(sats[0].inclinationDeg, 51.63, 0.05);
  CHECK_NEAR(sats[0].periodMinutes(), 92.9, 0.5);

  // A corrupted digit fails the checksum and the set is dropped.
  std::string broken = text;
  const size_t at = broken.find("51.6");
  CHECK(at != std::string::npos);
  broken[at] = '9';
  CHECK_EQ(parseTleFile(broken).size() + 1, sats.size());
  CHECK(parseTleFile("not a tle\nat all\n").empty());
}

TEST(sgp4_matches_satellite_js) {
  // Reference positions come from satellite.js, the library the web client uses
  // (tests/tools/gen_sgp4_expected.mjs). Both are ports of Vallado's SGP4, so
  // they should agree to well under a metre.
  std::map<std::string, Satellite> byId;
  for (const char* group : {"stations", "gps-ops"}) {
    for (Satellite& s : parseTleFile(slurp(std::string(OMNISIGHT_FIXTURES_DIR) + "/tle/" + group + ".tle"))) {
      byId[std::string(group) + ":" + std::to_string(s.noradId)] = std::move(s);
    }
  }
  std::ifstream in(std::string(OMNISIGHT_FIXTURES_DIR) + "/sgp4_expected.tsv");
  std::string line;
  int compared = 0, deepSpace = 0, gmstRows = 0;
  double worstKm = 0;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    const std::vector<std::string> c = splitTsvLine(line);
    if (c.size() < 9) continue;
    if (c[0] == "gmst") {
      const int64_t ms = std::strtoll(c[1].c_str(), nullptr, 10);
      CHECK_NEAR(wrapPi(greenwichSiderealTime(ms) - std::strtod(c[3].c_str(), nullptr)), 0.0, 1e-9);
      ++gmstRows;
      continue;
    }
    const auto found = byId.find(c[0] + ":" + c[1]);
    if (found == byId.end()) continue;
    double r[3], v[3];
    const bool ok = propagateTeme(found->second, std::strtod(c[2].c_str(), nullptr), r, v);
    CHECK(ok);
    if (!ok) continue;
    for (int k = 0; k < 3; ++k) {
      worstKm = std::max(worstKm, std::fabs(r[k] - std::strtod(c[3 + static_cast<size_t>(k)].c_str(), nullptr)));
      CHECK_NEAR(v[k], std::strtod(c[6 + static_cast<size_t>(k)].c_str(), nullptr), 1e-7);
    }
    if (found->second.periodMinutes() > 225.0) ++deepSpace;
    ++compared;
  }
  CHECK(compared > 150);
  CHECK(deepSpace > 50);  // the GPS constellation exercises the deep-space branch
  CHECK_EQ(gmstRows, 3);
  CHECK_MSG(worstKm < 1e-6, "worst position difference " + std::to_string(worstKm) + " km");
}

TEST(propagated_iss_is_where_a_station_should_be) {
  std::vector<Satellite> sats = parseTleFile(slurp(std::string(OMNISIGHT_FIXTURES_DIR) + "/tle/stations.tle"));
  const int64_t now = unixMsFromCivil(2026, 12, 1);
  const SatelliteState s = propagate(sats[0], now);
  CHECK(s.ok);
  const LatLon at = ecefToGeodetic(s.positionEcef);
  CHECK(at.height > 380000.0 && at.height < 440000.0);
  CHECK(std::fabs(at.lat) <= 51.7 * kDegToRad);
  // Ground-relative speed of a low orbit is a little under the inertial 7.66 km/s.
  CHECK_NEAR(length(s.velocityEcef), 7350.0, 250.0);
  // The orbit ring closes on itself and stays at station altitude.
  const std::vector<Vec3d> ring = orbitRing(sats[0], now, 90);
  CHECK_EQ(ring.size(), 91u);
  CHECK(length(ring.front() - ring.back()) < 60000.0);
  for (const Vec3d& p : ring) CHECK(length(p) > 6.7e6 && length(p) < 6.85e6);
}

// ---- Input -------------------------------------------------------------------------

TEST(stick_dead_zone_and_curve) {
  CHECK_NEAR(shapeStick(0.1f, 0.1f, 0.16f).x, 0.0, 0);         // inside the dead zone
  const Vec2 full = shapeStick(1.0f, 0.0f, 0.16f);
  CHECK_NEAR(full.x, 1.0, 1e-6);
  const Vec2 beyond = shapeStick(1.2f, 0.9f, 0.16f);            // corners report > 1
  CHECK_NEAR(std::sqrt(beyond.x * beyond.x + beyond.y * beyond.y), 1.0, 1e-5);
  // Monotonic, and gentle near the centre.
  float previous = 0;
  for (float x = 0.17f; x <= 1.0f; x += 0.01f) {
    const float shaped = shapeStick(x, 0, 0.16f).x;
    CHECK(shaped >= previous);
    previous = shaped;
  }
  CHECK(shapeStick(0.5f, 0, 0.16f).x < 0.3f);
}

TEST(button_edges_and_reconnect) {
  InputMapper mapper;
  InputSettings settings;
  GamepadState pad;
  pad.connected = true;
  pad.buttons = kButtonA;
  // Held on the very first frame: not a press (it belonged to whatever came before).
  CHECK(!mapper.update(pad, 1.0 / 60, settings).wasPressed(kButtonA));
  pad.buttons = 0;
  CHECK(mapper.update(pad, 1.0 / 60, settings).released & kButtonA);
  pad.buttons = kButtonA | kButtonX;
  const InputFrame down = mapper.update(pad, 1.0 / 60, settings);
  CHECK(down.wasPressed(kButtonA) && down.wasPressed(kButtonX));
  CHECK(!mapper.update(pad, 1.0 / 60, settings).wasPressed(kButtonA));  // still held: no repeat edge

  // Disconnect with A held, reconnect with A still held: no phantom press.
  pad.connected = false;
  CHECK(!mapper.update(pad, 1.0 / 60, settings).connected);
  pad.connected = true;
  pad.buttons = kButtonA;
  CHECK(!mapper.update(pad, 1.0 / 60, settings).wasPressed(kButtonA));
}

TEST(menu_navigation_repeats_at_a_steady_rate) {
  InputMapper mapper;
  InputSettings settings;
  GamepadState pad;
  pad.connected = true;
  mapper.update(pad, 1.0 / 60, settings);
  pad.buttons = kButtonDDown;
  int steps = 0;
  for (int i = 0; i < 60; ++i) steps += mapper.update(pad, 1.0 / 60, settings).navY;  // one second held
  CHECK(steps >= 6 && steps <= 9);  // first step at once, then ~11 a second after a 0.38 s delay
  // The stick works as a D-pad in menus, with +y (away) meaning up the list.
  mapper.reset();
  pad.buttons = 0;
  mapper.update(pad, 1.0 / 60, settings);
  pad.ly = 0.9f;
  CHECK_EQ(mapper.update(pad, 1.0 / 60, settings).navY, -1);
  // A long frame must not fire a burst.
  mapper.reset();
  pad.ly = 0;
  mapper.update(pad, 1.0 / 60, settings);
  pad.buttons = kButtonDRight;
  CHECK_EQ(mapper.update(pad, 1.0 / 60, settings).navX, 1);
  CHECK(mapper.update(pad, 5.0, settings).navX <= 1);
}

TEST(input_accessibility_swaps) {
  InputMapper mapper;
  InputSettings settings;
  GamepadState pad;
  pad.connected = true;
  pad.lx = 1.0f;
  pad.ry = 1.0f;
  pad.rt = 1.0f;
  InputFrame f = mapper.update(pad, 1.0 / 60, settings);
  CHECK(f.move.x > 0.9f && f.look.y > 0.9f && f.zoom > 0.9f);
  settings.swapSticks = true;
  settings.invertTiltY = true;
  f = mapper.update(pad, 1.0 / 60, settings);
  CHECK(f.look.x > 0.9f);       // the left stick now looks
  CHECK(f.move.y > 0.9f);       // the right stick now moves
  CHECK_NEAR(f.look.y, 0.0, 1e-6);
  pad.lt = 1.0f;
  CHECK_NEAR(mapper.update(pad, 1.0 / 60, settings).zoom, 0.0, 1e-6);  // both triggers cancel
}

// ---- Camera ------------------------------------------------------------------------

TEST(camera_view_looks_at_target) {
  GlobeCamera camera;
  CameraPose pose;
  pose.lat = 48.8566 * kDegToRad;
  pose.lon = 2.3522 * kDegToRad;
  pose.range = 50000.0;
  pose.heading = 40 * kDegToRad;
  pose.tilt = 55 * kDegToRad;
  camera.setPose(pose);
  const ViewState view = camera.viewState(1920, 1080);
  // The target projects to the centre of the screen, `range` away.
  float sx, sy;
  double depth;
  CHECK(view.project(geodeticToEcef(pose.lat, pose.lon, 0), &sx, &sy, &depth));
  CHECK_NEAR(sx, 960.0, 0.01);
  CHECK_NEAR(sy, 540.0, 0.01);
  CHECK_NEAR(depth, 50000.0, 0.01);
  // The ray through the centre pixel comes back down to the target.
  Vec3d hit;
  CHECK(rayEllipsoid(view.eye, view.rayThroughPixel(960, 540), &hit));
  CHECK(length(hit - geodeticToEcef(pose.lat, pose.lon, 0)) < 0.5);
  // A point ahead of the target (along the heading) appears above it on screen.
  const LatLon ahead = destinationPoint(pose.lat, pose.lon, pose.heading, 5000.0);
  CHECK(view.project(geodeticToEcef(ahead.lat, ahead.lon, 0), &sx, &sy));
  CHECK(sy < 540.0f);
  CHECK_NEAR(sx, 960.0, 2.0);
  // And a point to the right of the heading appears to the right.
  const LatLon right = destinationPoint(pose.lat, pose.lon, pose.heading + kPi / 2, 5000.0);
  CHECK(view.project(geodeticToEcef(right.lat, right.lon, 0), &sx, &sy));
  CHECK(sx > 960.0f);
}

TEST(camera_input_moves_the_expected_way) {
  GlobeCamera camera;
  CameraPose pose;
  pose.lat = 10 * kDegToRad;
  pose.lon = 20 * kDegToRad;
  pose.range = 1.0e6;
  camera.setPose(pose);
  for (int i = 0; i < 60; ++i) camera.applyInput({0, 1}, {}, 0, 1.0 / 60, 1.0);  // push up: north when heading is 0
  CHECK(camera.pose().lat > pose.lat);
  CHECK_NEAR(camera.pose().lon, pose.lon, 1e-9);
  for (int i = 0; i < 60; ++i) camera.applyInput({1, 0}, {}, 0, 1.0 / 60, 1.0);  // right: east
  CHECK(camera.pose().lon > pose.lon);
  const double before = camera.pose().range;
  for (int i = 0; i < 60; ++i) camera.applyInput({}, {}, 1.0f, 1.0 / 60, 1.0);
  CHECK(camera.pose().range < before * 0.3);
  for (int i = 0; i < 600; ++i) camera.applyInput({}, {}, 1.0f, 1.0 / 60, 1.0);
  CHECK_NEAR(camera.pose().range, kCameraMinRange, 1e-6);  // clamped, never through the ground
  for (int i = 0; i < 2000; ++i) camera.applyInput({}, {}, -1.0f, 1.0 / 60, 1.0);
  CHECK_NEAR(camera.pose().range, kCameraMaxRange, 1e-3);
  CHECK_NEAR(camera.pose().tilt, 0.0, 1e-9);  // no tilt allowed from that far out
  // Speed scales with the sensitivity setting.
  GlobeCamera slow, fast;
  slow.setPose(pose);
  fast.setPose(pose);
  slow.applyInput({0, 1}, {}, 0, 0.5, 0.5);
  fast.applyInput({0, 1}, {}, 0, 0.5, 2.0);
  CHECK_NEAR((fast.pose().lat - pose.lat) / (slow.pose().lat - pose.lat), 4.0, 0.01);
}

TEST(camera_never_crosses_the_pole_or_produces_nan) {
  GlobeCamera camera;
  CameraPose pose;
  pose.lat = 88 * kDegToRad;
  pose.range = 2.0e6;
  camera.setPose(pose);
  for (int i = 0; i < 2000; ++i) {
    camera.applyInput({0.3f, 1.0f}, {0.5f, 0.2f}, 0, 1.0 / 60, 1.0);
    const CameraPose& p = camera.pose();
    CHECK(std::isfinite(p.lat) && std::isfinite(p.lon) && std::isfinite(p.heading));
    CHECK(std::fabs(p.lat) <= 89.5 * kDegToRad + 1e-12);
    if (omnitest::failures()) return;
  }
  const ViewState view = camera.viewState(1280, 720);
  CHECK(std::isfinite(view.viewProj.m[0][0]) && std::isfinite(view.eye.x));
}

TEST(camera_flights) {
  GlobeCamera camera;
  CameraPose from;
  from.lat = 40.7 * kDegToRad;
  from.lon = -74 * kDegToRad;
  from.range = 80000.0;
  camera.setPose(from);
  CameraPose to = from;
  to.lat = 35.68 * kDegToRad;
  to.lon = 139.65 * kDegToRad;
  camera.flyTo(to, false);
  CHECK(camera.isFlying());
  double peak = 0;
  for (int i = 0; i < 600 && camera.isFlying(); ++i) {
    camera.update(1.0 / 60);
    peak = std::max(peak, camera.pose().range);
  }
  CHECK(!camera.isFlying());
  CHECK_NEAR(camera.pose().lat, to.lat, 1e-9);
  CHECK_NEAR(camera.pose().lon, to.lon, 1e-9);
  CHECK_NEAR(camera.pose().range, 80000.0, 1e-3);
  CHECK(peak > 5.0e6);  // an intercontinental hop climbs out
  // Reduced motion: no flight at all.
  camera.flyTo(from, true);
  CHECK(!camera.isFlying());
  CHECK_NEAR(camera.pose().lon, from.lon, 1e-12);
  // The player's input cancels a flight.
  camera.flyTo(to, false);
  camera.applyInput({1, 0}, {}, 0, 1.0 / 60, 1.0);
  CHECK(!camera.isFlying());
}

// ---- Providers ---------------------------------------------------------------------

TEST(adsb_response_parsing) {
  const std::string body = R"({"ac":[
    {"hex":"4ca7b3","flight":"RYR7TH  ","r":"EI-DWE","t":"B738","lat":48.9,"lon":2.4,"alt_baro":36000,"gs":450.2,"track":181.5,"baro_rate":-640,"squawk":"1000","seen_pos":2.5},
    {"hex":"3c6444","flight":"DLH400","lat":49.1,"lon":2.1,"alt_baro":"ground","gs":12},
    {"hex":"nopos","flight":"GHOST"},
    {"hex":"badlat","lat":123.0,"lon":2.0}
  ],"now":1})";
  std::vector<AircraftRecord> records;
  CHECK(parseAdsbResponse(body, 100.0, false, &records));
  CHECK_EQ(records.size(), 2u);
  if (records.size() != 2) return;
  CHECK_EQ(records[0].callsign, std::string("RYR7TH"));  // padding trimmed
  CHECK_NEAR(records[0].altitudeM, 36000 * 0.3048, 1e-6);
  CHECK_NEAR(records[0].groundSpeedMps, 450.2 * 0.514444, 1e-6);
  CHECK_NEAR(records[0].sampleSeconds, 97.5, 1e-9);
  CHECK_NEAR(records[0].verticalRateMps, -640 * 0.3048 / 60, 1e-9);
  CHECK(records[1].onGround);
  CHECK(std::isnan(records[1].trackDeg));
  CHECK(!parseAdsbResponse("{\"nope\":1}", 0, false, &records));
  CHECK(!parseAdsbResponse("<html>busy</html>", 0, false, &records));
}

TEST(usgs_feed_parsing) {
  const std::string body = R"({"type":"FeatureCollection","features":[
    {"id":"us1","properties":{"mag":6.1,"place":"100 km S of Somewhere","time":1796080000000,"url":"https://example.invalid/us1"},"geometry":{"type":"Point","coordinates":[142.5,38.2,35.0]}},
    {"id":"nomag","properties":{"mag":null,"place":"x","time":1},"geometry":{"type":"Point","coordinates":[1,2,3]}},
    {"id":"nogeo","properties":{"mag":2.0},"geometry":null}
  ]})";
  std::vector<QuakeRecord> quakes;
  CHECK(parseUsgsFeed(body, &quakes));
  CHECK_EQ(quakes.size(), 1u);
  if (quakes.size() != 1) return;
  CHECK_NEAR(quakes[0].magnitude, 6.1, 1e-12);
  CHECK_NEAR(quakes[0].lat * kRadToDeg, 38.2, 1e-9);
  CHECK_NEAR(quakes[0].lon * kRadToDeg, 142.5, 1e-9);
  CHECK_EQ(quakes[0].timeMs, 1796080000000LL);
  CHECK(!parseUsgsFeed("[]", &quakes));
}

TEST(search_folding_and_gazetteer) {
  CHECK_EQ(foldForSearch("Z\xC3\xBCrich"), std::string("zurich"));
  CHECK_EQ(foldForSearch("\xC5\x81\xC3\xB3" "d\xC5\xBA"), std::string("lodz"));
  CHECK_EQ(foldForSearch("S\xC3\xA3o Paulo"), std::string("sao paulo"));
  Gazetteer places;
  CHECK(places.load(OMNISIGHT_ASSETS_DIR));
  CHECK(places.cities().size() > 30000);
  const auto zurich = places.search("zurich", 5);
  CHECK(!zurich.empty());
  if (!zurich.empty()) CHECK_EQ(foldForSearch(zurich[0]->name), std::string("zurich"));
  // Prefix matches come before substring matches; results are capped.
  const auto san = places.search("san", 20);
  CHECK_EQ(san.size(), 20u);
  if (!san.empty()) CHECK(foldForSearch(san[0]->name).rfind("san", 0) == 0);
  CHECK(places.search("", 5).empty());
  CHECK(places.search("zzzzqqqq", 5).empty());
  const City* near = places.nearest(48.85 * kDegToRad, 2.35 * kDegToRad, 30000.0, 1000000);
  CHECK(near != nullptr);
  if (near) CHECK_EQ(near->name, std::string("Paris"));
  CHECK(places.nearest(0.0, -150 * kDegToRad, 50000.0) == nullptr);  // open Pacific
}

// ---- Settings ----------------------------------------------------------------------

TEST(settings_round_trip_and_tolerance) {
  Settings a;
  a.textScale = 1.75f;
  a.highContrast = true;
  a.narration = true;
  a.swapSticks = true;
  a.sensitivity = 0.5f;
  a.safeArea = 0.08f;
  a.style = VisualStyle::Thermal;
  a.satelliteSet = SatelliteSet::AllActive;
  a.layerEnabled[static_cast<int>(LayerId::Dams)] = true;
  a.layerEnabled[static_cast<int>(LayerId::Flights)] = false;
  a.firstRunDone = true;
  Settings b;
  b.parse(a.serialize());
  CHECK_NEAR(b.textScale, 1.75, 1e-6);
  CHECK(b.highContrast && b.narration && b.swapSticks && b.firstRunDone);
  CHECK_NEAR(b.sensitivity, 0.5, 1e-6);
  CHECK_NEAR(b.safeArea, 0.08, 1e-6);
  CHECK(b.style == VisualStyle::Thermal);
  CHECK(b.satelliteSet == SatelliteSet::AllActive);
  CHECK(b.layerEnabled[static_cast<int>(LayerId::Dams)]);
  CHECK(!b.layerEnabled[static_cast<int>(LayerId::Flights)]);
  // Garbage and out-of-range values cannot produce an unusable configuration.
  Settings c;
  c.parse("textScale=900\nsafeArea=-4\nstyle=77\nsensitivity=nan\ntextScale=inf\nunknown=1\n===\n\nlayer.bogus=1\n");
  CHECK_NEAR(c.textScale, 2.0, 1e-6);  // 900 clamps; the later "inf" is ignored
  CHECK_NEAR(c.safeArea, 0.0, 1e-6);
  CHECK(static_cast<int>(c.style) < static_cast<int>(VisualStyle::Count));
  CHECK(c.sensitivity >= 0.25f && c.sensitivity <= 2.0f);
}

// ---- Atlas and menus ---------------------------------------------------------------

namespace {
bool buildAtlas(Atlas* atlas, float pixelScale, float textScale) {
  std::vector<uint8_t> regular, bold;
  readFileBytes(std::string(OMNISIGHT_ASSETS_DIR) + "/fonts/JetBrainsMono-Regular.ttf", &regular);
  readFileBytes(std::string(OMNISIGHT_ASSETS_DIR) + "/fonts/JetBrainsMono-Bold.ttf", &bold);
  return atlas->build(regular, bold, pixelScale, textScale);
}
}  // namespace

TEST(atlas_bakes_at_every_supported_size) {
  // 720p at 100% up to 4K at 200%: every combination must fit an atlas.
  for (float pixelScale : {720.0f / 1080.0f, 1.0f, 1440.0f / 1080.0f, 2.0f}) {
    for (float textScale : {1.0f, 1.5f, 2.0f}) {
      Atlas atlas;
      CHECK_MSG(buildAtlas(&atlas, pixelScale, textScale), "scale " + std::to_string(pixelScale) + " x " + std::to_string(textScale));
      CHECK(atlas.width() <= 4096 && atlas.height() <= 4096);
      CHECK_NEAR(atlas.metrics(FontFace::Body).pixelSize, 28.0f * pixelScale * textScale, 1e-3);
      // Monospace: every ASCII glyph advances the same.
      CHECK_NEAR(atlas.glyph(FontFace::Body, 'i').advance, atlas.glyph(FontFace::Body, 'W').advance, 1e-3);
      CHECK_NEAR(atlas.measure(FontFace::Body, "abc"), 3 * atlas.glyph(FontFace::Body, 'a').advance, 1e-3);
      // Accented Latin and the degree sign are present (they appear in place names and coordinates).
      CHECK(atlas.glyph(FontFace::Body, 0xE9).advance > 0);
      CHECK(atlas.glyph(FontFace::Small, 0xB0).x1 > atlas.glyph(FontFace::Small, 0xB0).x0);
      // The white texel really is opaque white.
      const UvRect white = atlas.white();
      const int wx = static_cast<int>(white.u0 * atlas.width()), wy = static_cast<int>(white.v0 * atlas.height());
      const uint8_t* p = &atlas.pixels()[(static_cast<size_t>(wy) * atlas.width() + wx) * 4];
      CHECK(p[0] == 255 && p[3] == 255);
    }
  }
}

TEST(icons_have_the_right_silhouettes) {
  CHECK(iconCoverage(Icon::Plane, 0.0f, -0.9f) > 0.5f);   // nose at the top
  CHECK(iconCoverage(Icon::Plane, 0.8f, 0.4f) > 0.5f);    // wing tip
  CHECK(iconCoverage(Icon::Plane, 0.8f, -0.8f) < 0.5f);   // empty corner
  CHECK(iconCoverage(Icon::Ring, 0.0f, 0.0f) < 0.5f);     // hollow
  CHECK(iconCoverage(Icon::Ring, 0.85f, 0.0f) > 0.5f);
  CHECK(iconCoverage(Icon::Dot, 0.0f, 0.0f) > 0.5f);
  // Every icon draws something and none fills its whole cell (they would be indistinguishable).
  for (int i = 0; i < static_cast<int>(Icon::Count); ++i) {
    int filled = 0;
    for (int y = 0; y < 32; ++y) {
      for (int x = 0; x < 32; ++x) filled += iconCoverage(static_cast<Icon>(i), (x + 0.5f) / 16 - 1, (y + 0.5f) / 16 - 1) > 0.5f;
    }
    CHECK_MSG(filled > 20 && filled < 900, "icon " + std::to_string(i) + " filled " + std::to_string(filled));
  }
}

TEST(utf8_decoding_is_safe_on_bad_input) {
  size_t i = 0;
  CHECK_EQ(nextCodepoint("\xC3\xA9", &i), 0xE9u);
  CHECK_EQ(i, 2u);
  i = 0;
  CHECK_EQ(nextCodepoint("\xE2\x80", &i), 0xFFFDu);  // truncated
  CHECK_EQ(i, 2u);
  i = 0;
  CHECK_EQ(nextCodepoint("\xFF" "a", &i), 0xFFFDu);  // invalid lead byte
  CHECK_EQ(i, 1u);
  const std::string garbage = "\x80\xC3\xF0\x9F\xE2";
  for (size_t k = 0; k < garbage.size();) {
    const size_t before = k;
    nextCodepoint(garbage, &k);
    CHECK(k > before && k <= garbage.size());  // always advances, never overruns
  }
}

TEST(menu_focus_values_and_narration) {
  Menu menu;
  menu.title = "Test";
  int toggled = 0, adjusted = 0;
  MenuItem a;
  a.kind = MenuItem::Kind::Toggle;
  a.id = "a";
  a.label = "Alpha";
  a.on = true;
  a.activate = [&] { ++toggled; };
  MenuItem b;
  b.kind = MenuItem::Kind::Choice;
  b.id = "b";
  b.label = "Beta";
  b.value = "One";
  b.adjust = [&](int d) { adjusted += d; };
  MenuItem c;
  c.kind = MenuItem::Kind::Action;
  c.id = "c";
  c.label = "Gamma";
  c.enabled = false;
  c.activate = [&] { toggled += 100; };
  menu.items = {a, b, c};

  MenuState state;
  state.open();
  std::vector<std::string> said;
  const auto announce = [&](const std::string& text) { said.push_back(text); };
  CHECK_EQ(state.openingAnnouncement(menu), std::string("Test. Alpha, switch, on. 1 of 3"));

  InputFrame press;
  press.connected = true;
  press.pressed = kButtonA;
  state.handleInput(menu, press, announce);
  CHECK_EQ(toggled, 1);

  InputFrame down;
  down.connected = true;
  down.navY = 1;
  state.handleInput(menu, down, announce);
  CHECK_EQ(state.focusedId(), std::string("b"));
  CHECK_EQ(said.back(), std::string("Beta, One, choice, use left and right to change. 2 of 3"));
  InputFrame left;
  left.connected = true;
  left.navX = -1;
  state.handleInput(menu, left, announce);
  CHECK_EQ(adjusted, -1);
  state.handleInput(menu, press, announce);  // A also steps a choice forward
  CHECK_EQ(adjusted, 0);

  state.handleInput(menu, down, announce);
  CHECK_EQ(state.focusedId(), std::string("c"));
  state.handleInput(menu, press, announce);  // disabled: says so, does nothing
  CHECK_EQ(toggled, 1);
  CHECK_EQ(said.back(), std::string("Gamma, unavailable"));
  state.handleInput(menu, down, announce);   // wraps to the top
  CHECK_EQ(state.focusedId(), std::string("a"));
  InputFrame up;
  up.connected = true;
  up.navY = -1;
  state.handleInput(menu, up, announce);     // and back to the bottom
  CHECK_EQ(state.focusedId(), std::string("c"));

  InputFrame back;
  back.connected = true;
  back.pressed = kButtonB;
  CHECK(state.handleInput(menu, back, announce) == MenuResult::Back);

  // If the focused row disappears, focus lands on a row that exists.
  menu.items.pop_back();
  InputFrame idle;
  idle.connected = true;
  state.handleInput(menu, idle, announce);
  CHECK_EQ(state.focusedId(), std::string("a"));
}

TEST(strings) {
  CHECK_EQ(withThousands(0), std::string("0"));
  CHECK_EQ(withThousands(999), std::string("999"));
  CHECK_EQ(withThousands(1000), std::string("1,000"));
  CHECK_EQ(withThousands(-1234567), std::string("-1,234,567"));
  CHECK_EQ(formatLatLon(48.8566 * kDegToRad, -2.3522 * kDegToRad), std::string("48.8566\xC2\xB0N  2.3522\xC2\xB0W"));
  CHECK_EQ(formatDistance(850), std::string("850 m"));
  CHECK_EQ(formatDistance(12345), std::string("12.3 km"));
  CHECK_EQ(formatDistance(20000000), std::string("20,000 km"));
  CHECK_EQ(trimCopy("  a b \r\n"), std::string("a b"));
}

// ---- Globe tile selection ----------------------------------------------------------

namespace {

/** A renderer that only hands out ids: tile selection can be tested without drawing. */
class NullRenderer final : public IRenderer {
 public:
  TextureId createTexture(int, int, const uint8_t*) override { return next_++; }
  void destroyTexture(TextureId) override {}
  MeshId createMesh(const GlobeVertex*, size_t, const uint16_t*, size_t) override { return next_++; }
  void destroyMesh(MeshId) override {}
  void render(const FrameScene&) override {}

 private:
  uint32_t next_ = 1;
};

class NoHttp final : public IHttpClient {
 public:
  void get(const std::string&, HttpCallback callback) override {
    HttpResponse response;
    response.status = 404;
    callback(std::move(response));
  }
};

}  // namespace

TEST(tile_selection_covers_the_view_at_every_altitude) {
  NullRenderer renderer;
  NoHttp http;
  JobSystem jobs(0);
  MainQueue queue;
  DeviceProfile profile;
  StoragePaths paths;
  GlobeTiles globe(&renderer, &http, &jobs, &queue, profile, paths);

  int previousDeepest = 0;
  for (double range : {4.0e7, 2.0e7, 5.0e6, 1.0e6, 3.0e5, 1.2e5, 4.0e4, 8000.0, 1500.0, 320.0}) {
    for (double tiltDeg : {0.0, 70.0}) {
      GlobeCamera camera;
      CameraPose pose;
      pose.lat = 48.8566 * kDegToRad;
      pose.lon = 2.3522 * kDegToRad;
      pose.range = range;
      pose.tilt = tiltDeg * kDegToRad;
      pose.heading = 0.7;
      camera.setPose(pose);
      const ViewState view = camera.viewState(1920, 1080);
      FrameScene scene;
      globe.update(view, 0.0, &scene);
      queue.drain();
      const std::vector<TileId>& selected = globe.selected();
      const std::string where = "range " + std::to_string(range) + " tilt " + std::to_string(tiltDeg);
      CHECK_MSG(!selected.empty(), where);
      CHECK_MSG(selected.size() <= 700, where + " selected " + std::to_string(selected.size()));

      // The tile under the centre of the screen is among them, at some level.
      bool coversCentre = false;
      std::set<uint64_t> keys;
      int deepest = 0;
      for (const TileId& id : selected) {
        keys.insert(id.key());
        deepest = std::max<int>(deepest, id.z);
        if (tileContaining(pose.lat, pose.lon, id.z) == id) coversCentre = true;
      }
      CHECK_MSG(coversCentre, where);
      CHECK_EQ(keys.size(), selected.size());  // no duplicates
      // No tile is selected together with one of its ancestors (that would draw the same ground twice).
      for (const TileId& id : selected) {
        TileId up = id;
        while (up.z > 0) {
          up = up.parent();
          CHECK_MSG(!keys.count(up.key()), where + " ancestor also selected");
        }
      }
      if (tiltDeg == 0.0) {
        CHECK_MSG(deepest >= previousDeepest, where + " detail dropped while zooming in");
        previousDeepest = deepest;
      }
    }
  }
  CHECK(previousDeepest >= 17);  // street-level imagery is reachable
}

TEST(tile_mesh_lies_on_the_ellipsoid) {
  for (const TileId id : {TileId{2, 1, 1}, TileId{6, 33, 22}, TileId{14, 8296, 5635}}) {
    const TileBounds b = tileBounds(id);
    const Vec3d origin = geodeticToEcef((b.north + b.south) / 2, (b.west + b.east) / 2, 0);
    std::vector<GlobeVertex> vertices;
    std::vector<uint16_t> indices;
    buildTileMesh(id, origin, &vertices, &indices);
    CHECK(indices.size() % 3 == 0);
    int onSurface = 0, skirt = 0;
    for (const GlobeVertex& v : vertices) {
      const LatLon at = ecefToGeodetic(origin + Vec3d{v.px, v.py, v.pz});
      CHECK(v.u >= 0.0f && v.u <= 1.0f && v.v >= 0.0f && v.v <= 1.0f);
      CHECK(at.lat <= b.north + 1e-6 && at.lat >= b.south - 1e-6);
      // Float positions relative to the tile centre: sub-metre even for the largest tiles.
      if (std::fabs(at.height) < 1.0) ++onSurface;
      else if (at.height < 0) ++skirt;
      else CHECK_MSG(false, "vertex above the surface: " + std::to_string(at.height));
    }
    CHECK(onSurface > 200 && skirt > 0);
    for (uint16_t index : indices) CHECK(index < vertices.size());
  }
}

TEST(disk_cache_is_trimmed_oldest_first) {
  const std::string dir = std::string(OMNISIGHT_OUTPUT_DIR) + "/scratch/trim";
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  const std::string blob(1000, 'x');
  for (int i = 0; i < 10; ++i) {
    const std::string path = dir + "/a/" + std::to_string(i) + ".img";
    CHECK(writeFile(path, blob));
    // Make file i older than file i+1 without sleeping.
    std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now() - std::chrono::hours(100 - i), ec);
  }
  CHECK_EQ(trimDirectory(dir, 20000), 0u);            // under budget: untouched
  CHECK_EQ(trimDirectory(dir, 5000), 6000u);          // over: down to 80% of the budget
  std::string scratch;
  CHECK(!readFile(dir + "/a/0.img", &scratch));       // the oldest went first
  CHECK(!readFile(dir + "/a/5.img", &scratch));
  CHECK(readFile(dir + "/a/6.img", &scratch));        // the newest stayed
  CHECK(readFile(dir + "/a/9.img", &scratch));
  CHECK_EQ(trimDirectory(dir + "/does-not-exist", 1), 0u);
}
