// End-to-end scenarios: the whole application driven only through a virtual
// controller, with every network answer canned, rendered by the software
// renderer. Each scenario asserts on state and also leaves a screenshot in
// build/<preset>/test-output for a human to look at.
#include <cstring>

#include "check.h"
#include "world.h"

using namespace omni;
using namespace e2e;

namespace {

bool narrated(const HeadlessHost& host, const std::string& fragment) {
  for (const std::string& line : host.narrator.spoken) {
    if (line.find(fragment) != std::string::npos) return true;
  }
  return false;
}

bool logged(HeadlessHost& host, const std::string& fragment) {
  for (const std::string& line : host.app().narrationLog()) {
    if (line.find(fragment) != std::string::npos) return true;
  }
  return false;
}

}  // namespace

TEST(first_run_welcome_sets_up_accessibility_and_remembers_it) {
  {
    auto host = makeHost("first_run");
    std::string error;
    CHECK_MSG(host->start(&error), error);
    CHECK(host->app().screen() == Screen::Welcome);
    // The offer of narration is spoken even though narration is off.
    CHECK(narrated(*host, "Screen narration is off. Press A to turn it on."));
    host->settle();
    CHECK(host->screenshot(shot("01_welcome")));
    CHECK(uiWithinScreen(*host));

    // A on the first row turns narration on, and says so.
    host->press(kButtonA);
    CHECK(host->app().settings().narration);
    CHECK(narrated(*host, "Screen narration on"));

    // Down to text size; right twice: 150%.
    host->press(kButtonDDown);
    CHECK(narrated(*host, "Text size, 100%, choice"));
    host->press(kButtonDRight);
    host->press(kButtonDRight);
    CHECK_NEAR(host->app().settings().textScale, 1.5, 1e-6);
    CHECK(narrated(*host, "Text size, 150%"));

    // High contrast on.
    host->press(kButtonDDown);
    host->press(kButtonA);
    CHECK(host->app().settings().highContrast);
    host->draw();
    CHECK(uiWithinScreen(*host));
    CHECK(host->screenshot(shot("02_welcome_large_text_high_contrast")));

    // "Start exploring" is the last row; up from the top wraps to it.
    CHECK(focusRow(*host, "start"));
    host->press(kButtonA);
    CHECK(host->app().screen() == Screen::Globe);
    CHECK(host->app().settings().firstRunDone);
    CHECK(narrated(*host, "Left stick moves"));
  }
  {
    // A second launch: no welcome, same choices.
    HostConfig config;
    config.keepScratch = true;
    auto host = makeHost("first_run", config);
    std::string error;
    CHECK_MSG(host->start(&error), error);
    CHECK(host->app().screen() == Screen::Globe);
    CHECK(host->app().settings().narration);
    CHECK(host->app().settings().highContrast);
    CHECK_NEAR(host->app().settings().textScale, 1.5, 1e-6);
  }
}

TEST(globe_navigation_with_sticks_triggers_and_dpad) {
  auto host = makeHost("navigation");
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  host->settle();
  CHECK(host->screenshot(shot("03_globe_whole_earth")));

  const CameraPose start = host->app().camera().pose();
  // Every root tile has its own image once things settle; nothing is left loading.
  CHECK(host->app().globe().stats().drawn > 0);
  CHECK_EQ(host->app().globe().stats().withOwnImage, host->app().globe().stats().drawn);
  CHECK_EQ(host->app().globe().stats().loading, 0);

  // Right trigger zooms in.
  GamepadState pad = HeadlessHost::connectedPad();
  pad.rt = 1.0f;
  host->hold(pad, 1.5);
  const double afterZoom = host->app().camera().pose().range;
  CHECK(afterZoom < start.range * 0.2);

  // Left stick right moves east; up moves north.
  pad = HeadlessHost::connectedPad();
  pad.lx = 1.0f;
  host->hold(pad, 0.5);
  CHECK(wrapPi(host->app().camera().pose().lon - start.lon) > 0.001);
  pad = HeadlessHost::connectedPad();
  pad.ly = 1.0f;
  host->hold(pad, 0.5);
  CHECK(host->app().camera().pose().lat > start.lat);

  // Right stick rotates and tilts (tilt is only available once zoomed in).
  pad = HeadlessHost::connectedPad();
  pad.rt = 1.0f;
  host->hold(pad, 1.5);
  pad = HeadlessHost::connectedPad();
  pad.rx = 1.0f;
  pad.ry = 1.0f;
  host->hold(pad, 0.6);
  CHECK(host->app().camera().pose().heading > 0.3);
  CHECK(host->app().camera().pose().tilt > 0.3);
  host->settle();
  CHECK(host->screenshot(shot("04_globe_tilted_regional")));

  // Zooming in pulled in deeper imagery, and it all arrived.
  int deepest = 0;
  for (const TileId& id : host->app().globe().selected()) deepest = std::max<int>(deepest, id.z);
  CHECK(deepest >= 5);
  CHECK_EQ(host->app().globe().stats().withOwnImage, host->app().globe().stats().drawn);

  // Left stick click: north up, looking straight down.
  host->press(kButtonLStick);
  host->settle();
  CHECK_NEAR(host->app().camera().pose().heading, 0.0, 1e-9);
  CHECK_NEAR(host->app().camera().pose().tilt, 0.0, 1e-9);
  CHECK_EQ(host->app().toast(), std::string("North up"));

  // D-pad: digital zoom and rotation, no analogue input needed.
  const double before = host->app().camera().pose().range;
  host->press(kButtonDUp);
  host->settle();
  CHECK_NEAR(host->app().camera().pose().range, before / 1.8, before * 1e-6);
  host->press(kButtonDDown);
  host->settle();
  CHECK_NEAR(host->app().camera().pose().range, before, before * 1e-6);
  host->press(kButtonDRight);
  host->settle();
  CHECK_NEAR(host->app().camera().pose().heading, 30.0 * kDegToRad, 1e-9);
}

TEST(search_flies_to_a_typed_place) {
  auto host = makeHost("search");
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  host->settle();

  host->press(kButtonY);
  CHECK(host->app().screen() == Screen::Search);
  CHECK(logged(*host, "Go to a place"));
  host->settle();
  CHECK(host->screenshot(shot("05_search_suggestions")));

  // "Type a place name" opens the system keyboard; the player types "paris".
  host->textInput.answers.push_back("paris");
  host->press(kButtonA);
  CHECK_EQ(host->textInput.titles.size(), 1u);
  CHECK_EQ(host->app().searchQuery(), std::string("paris"));
  CHECK(logged(*host, "places found"));
  // Focus jumps to the first result, which is the city of that name.
  CHECK_EQ(host->app().menuState().focusedId(), std::string("search.result.0"));
  CHECK(host->app().menu().items.size() > 1);
  CHECK_EQ(host->app().menu().items[1].label, std::string("Paris, FR"));
  host->draw();
  CHECK(host->screenshot(shot("06_search_results")));

  host->press(kButtonA);
  CHECK(host->app().screen() == Screen::Globe);
  CHECK(host->app().camera().isFlying());
  CHECK_EQ(host->app().toast(), std::string("Going to Paris"));
  CHECK(host->settle());
  CHECK_NEAR(host->app().camera().pose().lat * kRadToDeg, 48.857, 0.01);
  CHECK_NEAR(host->app().camera().pose().lon * kRadToDeg, 2.352, 0.01);
  CHECK(host->app().camera().pose().range < 200000.0);

  // Cancelling the keyboard changes nothing.
  host->press(kButtonY);
  host->press(kButtonA);
  CHECK_EQ(host->app().searchQuery(), std::string("paris"));
  // A query with no match says so instead of showing an empty list.
  host->app().setSearchQuery("qqqqzzzz");
  host->frames(1);
  CHECK(logged(*host, "No places match qqqqzzzz"));
  CHECK_EQ(host->app().menu().items.back().id, std::string("search.none"));
}

TEST(flights_select_card_fly_to_and_follow) {
  auto host = makeHost("flights");
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  lookAt(*host, 48.8566, 2.3522, 120000.0);
  CHECK(host->settle());

  // The flights query was made around the view, and its aircraft are on screen.
  CHECK(host->http.requestCount("/v2/lat/48.857/lon/2.352/dist/250") >= 1);
  const Layer& flights = host->app().layer(LayerId::Flights);
  CHECK_EQ(flights.entities().size(), 40u);
  CHECK_EQ(flights.status(), std::string("40 aircraft"));
  CHECK(!host->app().contacts().empty());

  // A selects what is under the reticle: the aircraft 400 m from the centre.
  host->press(kButtonA);
  const Entity* selected = host->app().selected();
  CHECK(selected != nullptr);
  if (!selected) return;
  CHECK_EQ(selected->title, std::string("TEST000"));
  CHECK(logged(*host, "Selected TEST000. A320"));
  host->settle();
  CHECK(host->screenshot(shot("07_flight_selected_card")));
  CHECK(uiWithinScreen(*host));

  // Aircraft keep moving between reports (dead reckoning along their track).
  const Vec3d before = selected->ecef;
  host->frames(120);
  selected = host->app().selected();
  CHECK(selected != nullptr);
  if (!selected) return;
  const double moved = length(selected->ecef - before);
  CHECK_NEAR(moved, 180 * 0.514444 * 2.0, 25.0);  // 180 kt for two seconds

  // Right bumper steps to the next nearest contact; left bumper comes back.
  host->press(kButtonRB);
  CHECK(host->app().selected() && host->app().selected()->title != "TEST000");
  host->press(kButtonLB);
  CHECK(host->app().selected() && host->app().selected()->title == "TEST000");

  // Right stick click follows; the camera then stays on the aircraft.
  host->press(kButtonRStick);
  CHECK(host->app().following());
  CHECK(logged(*host, "Following TEST000"));
  host->frames(420);
  selected = host->app().selected();
  CHECK(selected != nullptr);
  if (!selected) return;
  const LatLon at = ecefToGeodetic(selected->ecef);
  CHECK(haversineM(at.lat, at.lon, host->app().camera().pose().lat, host->app().camera().pose().lon) < 5.0);

  // Selection survives data refreshes (the feed replaces its list every 8 seconds).
  CHECK(host->http.requestCount("/v2/lat/") >= 2);
  CHECK_EQ(host->app().selected()->title, std::string("TEST000"));

  // Moving the stick takes control back.
  GamepadState pad = HeadlessHost::connectedPad();
  pad.lx = -1.0f;
  host->hold(pad, 0.2);
  CHECK(!host->app().following());

  // A on the selection flies to it; B clears.
  lookAt(*host, at.lat * kRadToDeg, at.lon * kRadToDeg, 120000.0);
  host->frames(2);
  host->press(kButtonA);
  CHECK(host->app().camera().isFlying());
  CHECK(host->settle());
  CHECK(host->app().camera().pose().range < 60000.0);
  host->press(kButtonB);
  CHECK(host->app().selected() == nullptr);
  CHECK(logged(*host, "Selection cleared"));

  // The emergency squawk in the fixture is drawn in the alert colour.
  bool sawEmergency = false;
  for (const Entity& e : flights.entities()) {
    if (e.title == "TEST003") sawEmergency = e.color == Color::hex(0xff4d4d);
  }
  CHECK(sawEmergency);
}

TEST(layers_menu_toggles_layers_and_requests_stop) {
  auto host = makeHost("layers");
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  lookAt(*host, 48.8566, 2.3522, 400000.0);
  CHECK(host->settle());

  host->press(kButtonX);
  CHECK(host->app().screen() == Screen::Layers);
  host->frames(2);
  host->draw();
  CHECK(host->screenshot(shot("08_layers_menu")));
  CHECK(uiWithinScreen(*host));

  // Each live layer reports what it holds, in words.
  bool sawStatus = false;
  for (const MenuItem& item : host->app().menu().items) {
    if (item.id == "layer.flights") sawStatus = item.on && item.detail == "40 aircraft";
  }
  CHECK(sawStatus);

  // Flights is the first row: A turns it off, and the feed stops being polled.
  host->press(kButtonA);
  CHECK(!host->app().settings().layerEnabled[static_cast<int>(LayerId::Flights)]);
  CHECK(logged(*host, "Flights, off"));
  CHECK(host->app().layer(LayerId::Flights).entities().empty());
  const size_t requests = host->http.requestCount("/v2/lat/");
  host->frames(60 * 20);
  CHECK_EQ(host->http.requestCount("/v2/lat/"), requests);

  // Turn on military flights and the airports pack.
  CHECK(focusRow(*host, "layer.military"));
  host->press(kButtonA);
  CHECK(focusRow(*host, "layer.airports"));
  host->press(kButtonA);
  host->press(kButtonB);
  CHECK(host->app().screen() == Screen::Globe);
  CHECK(host->settle());
  CHECK_EQ(host->http.requestCount("/v2/mil"), 1u);
  CHECK_EQ(host->app().layer(LayerId::Military).entities().size(), 6u);
  CHECK(host->app().layer(LayerId::Airports).entities().size() > 5000);
  CHECK(host->screenshot(shot("09_layers_military_airports")));

  // The satellite catalogue is a choice: stepping it reloads the layer.
  host->press(kButtonX);
  CHECK(focusRow(*host, "satelliteSet"));
  host->press(kButtonDRight);
  CHECK(host->app().settings().satelliteSet == SatelliteSet::Extended);
  CHECK(logged(*host, "Satellite catalogue, Plus navigation and weather"));
  host->press(kButtonB);
  CHECK(host->settle());
  CHECK(host->http.requestCount("GROUP=gps-ops") >= 1);
}

TEST(satellites_propagate_and_show_an_orbit) {
  auto host = makeHost("satellites");
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  CHECK(host->settle());

  const Layer& sats = host->app().layer(LayerId::Satellites);
  CHECK(sats.entities().size() >= 20);
  CHECK(sats.health() == LayerHealth::Live);
  // Each group is downloaded once, then served from the cache directory.
  CHECK_EQ(host->http.requestCount("GROUP=stations"), 1u);

  // Find the ISS and look straight down at it.
  const Entity* iss = nullptr;
  for (const Entity& e : sats.entities()) {
    if (e.title == "ISS (ZARYA)") iss = &e;
  }
  CHECK(iss != nullptr);
  if (!iss) return;
  const LatLon at = ecefToGeodetic(iss->ecef);
  CHECK(at.height > 380000.0 && at.height < 440000.0);
  lookAt(*host, at.lat * kRadToDeg, at.lon * kRadToDeg, 3.0e6);
  host->frames(2);
  host->press(kButtonA);
  const Entity* selected = host->app().selected();
  CHECK(selected != nullptr);
  if (!selected) return;
  CHECK_EQ(selected->title, std::string("ISS (ZARYA)"));

  // It moves at orbital speed between frames (about 7.4 km/s over the ground frame).
  const Vec3d before = selected->ecef;
  host->frames(60);
  selected = host->app().selected();
  CHECK(selected != nullptr);
  if (!selected) return;
  CHECK_NEAR(length(selected->ecef - before), 7350.0, 400.0);

  // Its orbit is drawn as a line, along with a plumb line to the ground.
  host->draw();
  CHECK(host->scene.lineStrips.size() >= 2);
  CHECK(host->scene.lineVertices.size() > 150);
  CHECK(host->screenshot(shot("10_satellite_orbit")));

  // Following keeps the camera under it.
  host->press(kButtonRStick);
  host->frames(120);
  selected = host->app().selected();
  if (!selected) return;
  const LatLon now = ecefToGeodetic(selected->ecef);
  CHECK(haversineM(now.lat, now.lon, host->app().camera().pose().lat, host->app().camera().pose().lon) < 200.0);
}

TEST(earthquakes_are_listed_and_sized_by_magnitude) {
  auto host = makeHost("earthquakes");
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  lookAt(*host, 38.3, 142.4, 2.0e6);
  CHECK(host->settle());
  const Layer& quakes = host->app().layer(LayerId::Earthquakes);
  CHECK_EQ(quakes.entities().size(), 4u);
  CHECK_EQ(quakes.status(), std::string("4 in the past day"));
  float big = 0, small = 10;
  for (const Entity& e : quakes.entities()) {
    if (e.title == "M 6.4") big = e.size;
    if (e.title == "M 2.1") small = e.size;
  }
  CHECK(big > small * 1.5f);
  host->press(kButtonA);
  CHECK(host->app().selected() != nullptr);
  if (host->app().selected()) CHECK_EQ(host->app().selected()->title, std::string("M 6.4"));
  CHECK(host->screenshot(shot("11_earthquake")));
}

TEST(network_failures_degrade_gracefully) {
  HostConfig config;
  config.providers = false;
  auto host = makeHost("offline", config);
  // Nothing answers: tiles 404, every provider fails at the transport level.
  host->http.addFailure("adsb.lol");
  host->http.addFailure("usgs.gov");
  host->http.addFailure("celestrak.org");
  std::string error;
  HeadlessOptions options;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  lookAt(*host, 48.8566, 2.3522, 300000.0);
  // The app must reach a quiet state by itself instead of spinning on retries.
  CHECK(host->settle(3000));
  CHECK(host->app().layer(LayerId::Flights).health() == LayerHealth::Error);
  CHECK(host->app().layer(LayerId::Flights).status().find("Unavailable") == 0);
  CHECK(host->app().layer(LayerId::Earthquakes).health() == LayerHealth::Error);
  CHECK(host->app().layer(LayerId::Satellites).health() == LayerHealth::Error);
  CHECK(host->screenshot(shot("12_offline")));
  CHECK(uiWithinScreen(*host));
  // The globe still draws (placeholder ocean), and controls still work.
  CHECK(host->scene.tiles.size() > 2);
  host->press(kButtonX);
  CHECK(host->app().screen() == Screen::Layers);
  // A bundled layer needs no network at all.
  CHECK(focusRow(*host, "layer.dams"));
  host->press(kButtonA);
  host->frames(2);
  CHECK(host->app().layer(LayerId::Dams).entities().size() > 500);
}

TEST(provider_recovers_after_an_outage) {
  HostConfig config;
  config.providers = false;
  auto host = makeHost("recovery", config);
  bool online = false;
  HeadlessHost* raw = host.get();
  host->http.addHandler([&online, raw](const std::string& url, HttpResponse* response) {
    if (url.find("usgs.gov") == std::string::npos) return false;
    if (!online) {
      response->status = 503;
      return true;
    }
    response->status = 200;
    response->body = quakeBody(raw->clockMs);
    return true;
  });
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  host->frames(30);
  CHECK(host->app().layer(LayerId::Earthquakes).health() == LayerHealth::Error);
  CHECK(host->app().layer(LayerId::Earthquakes).status().find("HTTP 503") != std::string::npos);
  online = true;
  host->frames(60 * 61);  // a failed fetch is retried after a minute
  CHECK(host->app().layer(LayerId::Earthquakes).health() == LayerHealth::Live);
  CHECK_EQ(host->app().layer(LayerId::Earthquakes).entities().size(), 4u);
}

TEST(controller_disconnect_and_reconnect) {
  auto host = makeHost("controller");
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  host->settle();
  const CameraPose before = host->app().camera().pose();

  GamepadState gone;  // not connected, but with garbage values a dying pad might report
  gone.lx = 1.0f;
  gone.rt = 1.0f;
  gone.buttons = kButtonA | kButtonX;
  host->frames(30, gone);
  CHECK_EQ(host->app().toast(), std::string("Controller disconnected"));
  CHECK(host->app().screen() == Screen::Globe);            // X was not acted on
  CHECK_NEAR(host->app().camera().pose().lon, before.lon, 1e-12);  // nor was the stick
  host->draw();
  CHECK(host->screenshot(shot("13_controller_disconnected")));

  // It comes back with X held down: that must not open the layers menu.
  GamepadState back = HeadlessHost::connectedPad();
  back.buttons = kButtonX;
  host->frames(5, back);
  CHECK(host->app().screen() == Screen::Globe);
  host->frames(2);
  host->press(kButtonX);  // a real press does
  CHECK(host->app().screen() == Screen::Layers);
}

TEST(visual_styles_change_the_picture_but_not_the_ui) {
  auto host = makeHost("styles");
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  lookAt(*host, 20.0, 10.0, 9.0e6);
  host->settle();
  host->frames(300);  // let the "North up"/toast area clear
  host->draw();
  const int cx = host->renderer.width() / 2, cy = host->renderer.height() / 2 + 120;
  const Color normal = host->renderer.pixel(cx, cy);
  // A HUD pixel: the accent bar at the left edge of the place block.
  const int hudX = static_cast<int>(host->renderer.width() * 0.05f) + 1, hudY = static_cast<int>(host->renderer.height() * 0.05f) + 8;
  const Color hudNormal = host->renderer.pixel(hudX, hudY);

  host->press(kButtonView);
  CHECK(host->app().settings().style == VisualStyle::NightVision);
  CHECK_EQ(host->app().toast(), std::string("Visual style: Night vision"));
  host->draw();
  const Color nv = host->renderer.pixel(cx, cy);
  CHECK(nv.g > nv.r * 2 && nv.g > nv.b * 2);  // green phosphor
  CHECK(host->renderer.pixel(hudX, hudY) == hudNormal);  // the HUD is never graded
  CHECK(host->screenshot(shot("14_style_night_vision")));

  host->press(kButtonView);
  host->draw();
  CHECK(host->app().settings().style == VisualStyle::Thermal);
  CHECK(host->screenshot(shot("15_style_thermal")));

  host->press(kButtonView);
  host->draw();
  const Color noir = host->renderer.pixel(cx, cy);
  CHECK(noir.r == noir.g && noir.g == noir.b);
  CHECK(host->screenshot(shot("16_style_noir")));

  host->press(kButtonView);
  host->draw();
  CHECK(host->app().settings().style == VisualStyle::Normal);
  CHECK(host->renderer.pixel(cx, cy) == normal);
}

TEST(settings_menu_reaches_everything_by_controller) {
  auto host = makeHost("settings");
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  host->settle();
  host->press(kButtonMenu);
  CHECK(host->app().screen() == Screen::Settings);
  host->draw();
  CHECK(host->screenshot(shot("17_settings")));

  CHECK(focusRow(*host, "sensitivity"));
  host->press(kButtonDLeft);
  host->press(kButtonDLeft);
  CHECK_NEAR(host->app().settings().sensitivity, 0.5, 1e-6);
  CHECK(logged(*host, "Camera speed, 50%"));
  CHECK(focusRow(*host, "swapSticks"));
  host->press(kButtonA);
  CHECK(host->app().settings().swapSticks);
  CHECK(focusRow(*host, "safeArea"));
  for (int i = 0; i < 20; ++i) host->press(kButtonDRight);
  CHECK_NEAR(host->app().settings().safeArea, 0.10, 1e-6);  // clamps at 10%

  // Controls and About are reachable, and B returns to Settings rather than dropping to the globe.
  CHECK(focusRow(*host, "help"));
  host->press(kButtonA);
  CHECK(host->app().screen() == Screen::Help);
  CHECK(logged(*host, "Controls. Everything can be done from the controller"));
  host->draw();
  CHECK(host->screenshot(shot("18_controls_help")));
  host->press(kButtonDDown);
  CHECK(logged(*host, "Right stick. Rotate and tilt. 2 of 14"));
  host->press(kButtonB);
  CHECK(host->app().screen() == Screen::Settings);
  CHECK(focusRow(*host, "about"));
  host->press(kButtonA);
  CHECK(host->app().screen() == Screen::About);
  host->draw();
  CHECK(host->screenshot(shot("19_about")));
  host->press(kButtonMenu);  // Menu closes all the way from anywhere
  CHECK(host->app().screen() == Screen::Globe);

  // With sticks swapped, the right stick now pans.
  const double lon = host->app().camera().pose().lon;
  GamepadState pad = HeadlessHost::connectedPad();
  pad.rx = 1.0f;
  host->hold(pad, 0.5);
  CHECK(wrapPi(host->app().camera().pose().lon - lon) > 0.0005);
}

TEST(layout_fits_every_resolution_and_text_size) {
  // The same screens at 720p, 1080p, 1440p (Series S) and 4K (Series X), at 100% and 200% text,
  // with the widest safe-area margin: nothing may be drawn off screen.
  const int sizes[][2] = {{1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
  for (const auto& size : sizes) {
    for (float textScale : {1.0f, 2.0f}) {
      HostConfig config;
      config.width = size[0];
      config.height = size[1];
      const std::string name = "layout_" + std::to_string(size[1]) + (textScale > 1.5f ? "_200" : "_100");
      auto host = makeHost(name, config);
      // Pre-seed settings so the run starts with the size under test.
      Settings seed;
      seed.textScale = textScale;
      seed.safeArea = 0.10f;
      seed.firstRunDone = true;
      seed.layerEnabled[static_cast<int>(LayerId::Airports)] = true;
      seed.save(std::string(OMNISIGHT_OUTPUT_DIR) + "/scratch/" + name + "/settings.cfg");
      std::string error;
      CHECK_MSG(host->start(&error), error);
      lookAt(*host, 48.8566, 2.3522, 150000.0);
      host->settle();
      host->press(kButtonA);  // a selection, so the card is up too
      host->frames(3);
      float worst = 0;
      CHECK_MSG(uiWithinScreen(*host, &worst), name + " globe overflow " + std::to_string(worst));
      if (size[1] == 1080 || (size[1] == 2160 && textScale > 1.5f)) {
        host->draw();
        CHECK(host->screenshot(shot("20_" + name + "_globe")));
      }
      for (uint32_t button : {static_cast<uint32_t>(kButtonX), static_cast<uint32_t>(kButtonY), static_cast<uint32_t>(kButtonMenu)}) {
        host->press(button);
        CHECK(host->app().screen() != Screen::Globe);
        // Walk the whole list so scrolling is exercised too.
        for (size_t i = 0; i < host->app().menu().items.size() + 1; ++i) {
          host->press(kButtonDDown);
          host->frames(12);
          CHECK_MSG(uiWithinScreen(*host, &worst), name + " menu overflow " + std::to_string(worst));
        }
        if (size[1] == 1080 && textScale > 1.5f && button == kButtonMenu) {
          host->draw();
          CHECK(host->screenshot(shot("21_" + name + "_settings")));
        }
        host->press(kButtonMenu);
        if (host->app().screen() != Screen::Globe) host->press(kButtonMenu);
        CHECK(host->app().screen() == Screen::Globe);
      }
    }
  }
}

TEST(worker_threads_produce_the_same_world) {
  // The same session with real worker threads: asynchronous decode, parse and
  // propagation must converge on the state the single-threaded run reaches.
  HostConfig config;
  config.workerThreads = 4;
  auto host = makeHost("threaded", config);
  std::string error;
  CHECK_MSG(host->start(&error), error);
  skipWelcome(*host);
  lookAt(*host, 48.8566, 2.3522, 120000.0);
  CHECK(host->settle(20000));
  CHECK_EQ(host->app().layer(LayerId::Flights).entities().size(), 40u);
  CHECK(host->app().layer(LayerId::Satellites).entities().size() >= 20);
  CHECK_EQ(host->app().layer(LayerId::Earthquakes).entities().size(), 4u);
  CHECK_EQ(host->app().globe().stats().withOwnImage, host->app().globe().stats().drawn);
  // Churn: sweep the camera so tiles load and evict while layers refresh.
  GamepadState pad = HeadlessHost::connectedPad();
  pad.lx = 1.0f;
  pad.rx = 0.4f;
  for (int i = 0; i < 600; ++i) {
    pad.rt = (i / 100) % 2 == 0 ? 0.6f : 0.0f;
    pad.lt = (i / 100) % 2 == 0 ? 0.0f : 0.6f;
    host->frame(pad, 1.0 / 60.0, i % 150 == 0);
  }
  CHECK(host->settle(20000));
  host->press(kButtonA);
  CHECK(host->screenshot(shot("22_threaded")));
}

TEST(resources_are_released) {
  size_t textures = 0, meshes = 0;
  {
    auto host = makeHost("resources");
    std::string error;
    CHECK_MSG(host->start(&error), error);
    skipWelcome(*host);
    // Wander far enough to create and evict plenty of tiles.
    for (int stop = 0; stop < 6; ++stop) {
      lookAt(*host, -40.0 + stop * 17.0, stop * 55.0 - 120.0, stop % 2 ? 60000.0 : 900000.0, stop % 2 ? 60.0 : 0.0);
      host->settle();
    }
    textures = host->renderer.liveTextures();
    meshes = host->renderer.liveMeshes();
    CHECK(textures > 20 && meshes > 20);
    // Changing the text size replaces the atlas rather than leaking the old one.
    host->press(kButtonMenu);
    CHECK(focusRow(*host, "textScale"));
    const size_t beforeAtlas = host->renderer.liveTextures();
    host->press(kButtonDRight);
    CHECK_EQ(host->renderer.liveTextures(), beforeAtlas);
    // Destroying the app must hand every texture and mesh back.
    host->shutdown();
    CHECK_EQ(host->renderer.liveTextures(), 0u);
    CHECK_EQ(host->renderer.liveMeshes(), 0u);
  }
}
