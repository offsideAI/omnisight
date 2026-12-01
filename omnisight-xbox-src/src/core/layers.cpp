#include "core/layers.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <unordered_set>

#include "core/fileio.h"
#include "core/geo.h"
#include "core/json.h"
#include "core/strings.h"
#include "core/timeutil.h"

namespace omni {

namespace {

constexpr double kFeetToMetres = 0.3048;
constexpr double kKnotsToMps = 0.514444;

}  // namespace

// ---- Fetcher -----------------------------------------------------------------------

void Fetcher::start(const LayerContext& ctx, const std::string& url, const std::string& cacheFile,
                    double cacheTtlSeconds, Parse parse, Deliver deliver) {
  if (*inFlight_) return;
  *inFlight_ = true;

  std::shared_ptr<AsyncScope::State> state = scope_.state;
  std::shared_ptr<bool> inFlight = inFlight_;
  IHttpClient* http = ctx.http;
  JobSystem* jobs = ctx.jobs;
  MainQueue* mainQueue = ctx.mainQueue;

  const auto finish = [state, inFlight, deliver, mainQueue](std::shared_ptr<void> result, std::string error) {
    mainQueue->post([state, inFlight, deliver, result, error]() {
      *inFlight = false;
      {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->alive) return;
      }
      deliver(result, error);
    });
  };

  jobs->run([=]() {
    std::string cached;
    const bool haveCache = !cacheFile.empty() && readFile(cacheFile, &cached) && !cached.empty();
    if (haveCache) {
      const double age = fileAgeSeconds(cacheFile);
      if (age >= 0 && age < cacheTtlSeconds) {
        if (std::shared_ptr<void> result = parse(cached)) {
          finish(result, "");
          return;
        }
      }
    }
    http->get(url, [=](HttpResponse&& response) {
      std::lock_guard<std::mutex> lock(state->mutex);
      if (!state->alive) return;
      jobs->run([=, response = std::move(response)]() {
        std::string error;
        if (response.ok()) {
          if (std::shared_ptr<void> result = parse(response.body)) {
            if (!cacheFile.empty()) writeFile(cacheFile, response.body);
            finish(result, "");
            return;
          }
          error = "Unexpected response";
        } else if (response.status != 0) {
          error = "HTTP " + std::to_string(response.status);
        } else {
          error = response.error.empty() ? "No connection" : response.error;
        }
        // A stale copy beats nothing.
        if (haveCache) {
          if (std::shared_ptr<void> result = parse(cached)) {
            finish(result, "");
            return;
          }
        }
        finish(nullptr, error);
      });
    });
  });
}

// ---- Flights -----------------------------------------------------------------------

bool parseAdsbResponse(const std::string& body, double receivedSeconds, bool military, std::vector<AircraftRecord>* out) {
  JsonValue root;
  if (!parseJson(body, &root) || !root.isObject() || !root["ac"].isArray()) return false;
  out->clear();
  out->reserve(root["ac"].size());
  for (const JsonValue& ac : root["ac"].array()) {
    if (!ac["lat"].isNumber() || !ac["lon"].isNumber() || !ac["hex"].isString()) continue;
    AircraftRecord r;
    r.hex = ac["hex"].string();
    r.callsign = trimCopy(ac["flight"].stringOr(""));
    r.registration = ac["r"].stringOr("");
    r.type = ac["t"].stringOr("");
    r.squawk = ac["squawk"].stringOr("");
    r.category = ac["category"].stringOr("");
    r.lat = ac["lat"].number() * kDegToRad;
    r.lon = ac["lon"].number() * kDegToRad;
    if (std::fabs(r.lat) > kPi / 2 || std::fabs(r.lon) > kPi) continue;
    const JsonValue& alt = ac["alt_baro"];
    if (alt.isString() && alt.string() == "ground") {
      r.onGround = true;
    } else if (alt.isNumber()) {
      r.altitudeM = alt.number() * kFeetToMetres;
    } else if (ac["alt_geom"].isNumber()) {
      r.altitudeM = ac["alt_geom"].number() * kFeetToMetres;
    }
    r.groundSpeedMps = ac["gs"].number(0.0) * kKnotsToMps;
    if (ac["track"].isNumber()) r.trackDeg = ac["track"].number();
    else if (ac["true_heading"].isNumber()) r.trackDeg = ac["true_heading"].number();
    r.verticalRateMps = ac["baro_rate"].number(0.0) * kFeetToMetres / 60.0;
    // `seen_pos` is how many seconds old the position already was on arrival.
    r.sampleSeconds = receivedSeconds - clampValue(ac["seen_pos"].number(0.0), 0.0, 60.0);
    r.military = military;
    out->push_back(std::move(r));
  }
  return true;
}

FlightsLayer::FlightsLayer(bool military)
    : Layer(military ? LayerId::Military : LayerId::Flights, military ? "Military flights" : "Flights",
            military ? "Military aircraft broadcasting ADS-B, worldwide" : "Live aircraft around the view", !military),
      military_(military) {
  attribution_ = "Aircraft: adsb.lol (ODbL)";
  baseSymbolSize_ = military ? 30.0f : 28.0f;
}

void FlightsLayer::setEnabled(bool enabled) {
  Layer::setEnabled(enabled);
  if (!enabled) {
    records_.clear();
    entities_.clear();
    haveQuery_ = false;
    lastFetchSeconds_ = -1e9;
  }
}

void FlightsLayer::update(const LayerContext& ctx) {
  // The around-the-view query covers 250 nautical miles, so it only makes
  // sense once the view is regional.
  constexpr double kMaxRange = 3.0e6;
  const bool inRange = military_ || ctx.camera.range <= kMaxRange;
  bool wantFetch = false;
  if (inRange && !fetcher_.inFlight()) {
    const double since = ctx.nowSeconds - lastFetchSeconds_;
    if (military_) {
      wantFetch = since >= 30.0;
    } else {
      const bool moved = !haveQuery_ || haversineM(queryLat_, queryLon_, ctx.camera.lat, ctx.camera.lon) > 150000.0;
      wantFetch = since >= 8.0 || (moved && since >= 2.5);
    }
  }
  if (wantFetch) {
    lastFetchSeconds_ = ctx.nowSeconds;
    std::string url;
    if (military_) {
      url = apiBase + "/v2/mil";
    } else {
      queryLat_ = ctx.camera.lat;
      queryLon_ = ctx.camera.lon;
      haveQuery_ = true;
      url = apiBase + strFormat("/v2/lat/%.3f/lon/%.3f/dist/250", queryLat_ * kRadToDeg, queryLon_ * kRadToDeg);
    }
    const bool military = military_;
    const double received = ctx.nowSeconds;
    fetcher_.start(
        ctx, url, "", 0.0,
        [military, received](const std::string& body) -> std::shared_ptr<void> {
          auto records = std::make_shared<std::vector<AircraftRecord>>();
          if (!parseAdsbResponse(body, received, military, records.get())) return nullptr;
          return records;
        },
        [this](std::shared_ptr<void> result, const std::string& error) {
          if (!result) {
            lastError_ = error;
            return;
          }
          lastError_.clear();
          records_ = std::move(*std::static_pointer_cast<std::vector<AircraftRecord>>(result));
          entities_.clear();  // rebuilt below, on the next update
        });
  }

  if (entities_.size() != records_.size()) rebuildEntities(ctx);

  // Dead-reckon between reports so aircraft glide instead of hopping.
  for (size_t i = 0; i < records_.size(); ++i) {
    const AircraftRecord& r = records_[i];
    Entity& e = entities_[i];
    const double dt = clampValue(ctx.nowSeconds - r.sampleSeconds, 0.0, 30.0);
    double lat = r.lat, lon = r.lon;
    if (!r.onGround && r.groundSpeedMps > 1.0 && !std::isnan(r.trackDeg)) {
      const LatLon p = destinationPoint(r.lat, r.lon, r.trackDeg * kDegToRad, r.groundSpeedMps * dt);
      lat = p.lat;
      lon = p.lon;
    }
    e.lat = lat;
    e.lon = lon;
    e.altitude = r.onGround ? 0.0 : std::max(0.0, r.altitudeM + r.verticalRateMps * dt);
    e.ecef = geodeticToEcef(lat, lon, e.altitude);
  }

  if (!lastError_.empty() && records_.empty()) {
    health_ = LayerHealth::Error;
    status_ = "Unavailable: " + lastError_;
  } else if (!inRange && records_.empty()) {
    health_ = LayerHealth::Idle;
    status_ = "Zoom in to load live flights";
  } else if (records_.empty() && fetcher_.inFlight()) {
    health_ = LayerHealth::Loading;
    status_ = "Loading\xE2\x80\xA6";
  } else {
    health_ = LayerHealth::Live;
    status_ = withThousands(static_cast<int64_t>(records_.size())) + " aircraft";
  }
}

void FlightsLayer::rebuildEntities(const LayerContext&) {
  entities_.clear();
  entities_.reserve(records_.size());
  for (size_t i = 0; i < records_.size(); ++i) {
    const AircraftRecord& r = records_[i];
    Entity e;
    e.layer = id_;
    e.id = r.hex;
    e.title = !r.callsign.empty() ? r.callsign : (!r.registration.empty() ? r.registration : upperCopy(r.hex));
    e.subtitle = r.type.empty() ? (military_ ? "Military aircraft" : "Aircraft") : r.type;
    if (!r.registration.empty() && r.registration != e.title) e.subtitle += " \xC2\xB7 " + r.registration;
    e.icon = military_ ? Icon::Jet : Icon::Plane;
    const bool emergency = r.squawk == "7500" || r.squawk == "7600" || r.squawk == "7700";
    e.color = emergency ? Color::hex(0xff4d4d) : (military_ ? Color::hex(0xff8a4c) : Color::hex(0xf5e04a));
    e.size = emergency ? 1.35f : 1.0f;
    e.headingDeg = static_cast<float>(r.trackDeg);
    e.record = static_cast<uint32_t>(i);
    entities_.push_back(std::move(e));
  }
}

void FlightsLayer::describe(const Entity& entity, const LayerContext& ctx, std::vector<Field>* fields) const {
  if (entity.record >= records_.size()) return;
  const AircraftRecord& r = records_[entity.record];
  if (!r.callsign.empty()) fields->push_back({"Callsign", r.callsign});
  if (!r.registration.empty()) fields->push_back({"Registration", r.registration});
  if (!r.type.empty()) fields->push_back({"Type", r.type});
  if (r.onGround) {
    fields->push_back({"Altitude", "On the ground"});
  } else {
    fields->push_back({"Altitude", withThousands(static_cast<int64_t>(std::lround(entity.altitude / kFeetToMetres / 25.0) * 25)) +
                                       " ft (" + withThousands(static_cast<int64_t>(std::lround(entity.altitude))) + " m)"});
  }
  fields->push_back({"Ground speed", strFormat("%.0f kt (%.0f km/h)", r.groundSpeedMps / kKnotsToMps, r.groundSpeedMps * 3.6)});
  if (!std::isnan(r.trackDeg)) fields->push_back({"Track", strFormat("%03.0f\xC2\xB0", r.trackDeg)});
  if (std::fabs(r.verticalRateMps) > 0.5) {
    fields->push_back({"Vertical rate", strFormat("%+.0f ft/min", r.verticalRateMps / kFeetToMetres * 60.0)});
  }
  if (!r.squawk.empty()) fields->push_back({"Squawk", r.squawk});
  fields->push_back({"ICAO address", upperCopy(r.hex)});
  fields->push_back({"Position", formatLatLon(entity.lat, entity.lon)});
  fields->push_back({"Last report", strFormat("%.0f s ago", std::max(0.0, ctx.nowSeconds - r.sampleSeconds))});
}

// ---- Satellites --------------------------------------------------------------------

const char* satelliteSetName(SatelliteSet set) {
  switch (set) {
    case SatelliteSet::Essentials: return "Stations and brightest";
    case SatelliteSet::Extended: return "Plus navigation and weather";
    case SatelliteSet::AllActive: return "All active satellites";
    default: return "";
  }
}

SatellitesLayer::SatellitesLayer()
    : Layer(LayerId::Satellites, "Satellites", "Satellites in orbit right now, from published orbital elements", true) {
  attribution_ = "Orbits: CelesTrak";
  baseSymbolSize_ = 22.0f;
  setSet(SatelliteSet::Essentials);
}

void SatellitesLayer::setSet(SatelliteSet set) {
  set_ = set;
  groups_.clear();
  const auto add = [this](const char* id) {
    auto group = std::make_unique<Group>();
    group->id = id;
    groups_.push_back(std::move(group));
  };
  if (set == SatelliteSet::AllActive) {
    add("active");
  } else {
    add("stations");
    add("visual");
    if (set == SatelliteSet::Extended) {
      add("gps-ops");
      add("galileo");
      add("weather");
    }
  }
  catalog_ = std::make_shared<Catalog>();
  snapshot_.reset();
  entities_.clear();
  catalogChanged_ = true;
}

bool SatellitesLayer::busy() const {
  if (!snapshot_ && catalog_ && !catalog_->sats.empty()) return true;  // first propagation pending
  for (const auto& group : groups_) {
    if (!group->loaded && !group->failed) return true;
  }
  return false;
}

void SatellitesLayer::requestGroups(const LayerContext& ctx) {
  for (auto& groupPtr : groups_) {
    Group* group = groupPtr.get();
    if (group->loaded || group->fetcher.inFlight() || ctx.nowSeconds < group->retryAt) continue;
    const std::string id = group->id;
    const std::string url = apiBase + "/NORAD/elements/gp.php?GROUP=" + id + "&FORMAT=tle";
    const std::string cacheFile =
        ctx.paths && !ctx.paths->cacheDir.empty() ? ctx.paths->cacheDir + "/celestrak/" + id + ".tle" : std::string();
    const double now = ctx.nowSeconds;
    // CelesTrak asks clients not to re-download element sets more often than
    // they change (a few times a day); three hours matches the web client.
    group->fetcher.start(
        ctx, url, cacheFile, 3.0 * 3600.0,
        [](const std::string& body) -> std::shared_ptr<void> {
          auto sats = std::make_shared<std::vector<Satellite>>(parseTleFile(body));
          if (sats->empty()) return nullptr;
          return sats;
        },
        [this, group, id, now](std::shared_ptr<void> result, const std::string&) {
          if (!result) {
            group->failed = true;
            group->retryAt = now + 60.0;
            return;
          }
          group->failed = false;
          group->loaded = true;
          mergeGroup(id, std::move(*std::static_pointer_cast<std::vector<Satellite>>(result)));
        });
  }
}

void SatellitesLayer::mergeGroup(const std::string& group, std::vector<Satellite> sats) {
  // Build a new catalogue rather than growing the one a worker may be propagating.
  auto next = std::make_shared<Catalog>();
  std::unordered_set<int> seen;
  {
    std::lock_guard<std::mutex> lock(catalog_->mutex);
    next->sats = catalog_->sats;
    next->groups = catalog_->groups;
  }
  for (const Satellite& s : next->sats) seen.insert(s.noradId);
  for (Satellite& s : sats) {
    if (!seen.insert(s.noradId).second) continue;
    next->sats.push_back(std::move(s));
    next->groups.push_back(group);
  }
  catalog_ = next;
  snapshot_.reset();
  entities_.clear();
  catalogChanged_ = true;
}

void SatellitesLayer::schedulePropagation(const LayerContext& ctx) {
  if (*propagating_ || catalog_->sats.empty()) return;
  if (!catalogChanged_ && ctx.nowSeconds - lastPropagateSeconds_ < 1.0) return;
  catalogChanged_ = false;
  lastPropagateSeconds_ = ctx.nowSeconds;
  *propagating_ = true;

  std::shared_ptr<Catalog> catalog = catalog_;
  std::shared_ptr<AsyncScope::State> state = scope_.state;
  std::shared_ptr<bool> propagating = propagating_;
  MainQueue* mainQueue = ctx.mainQueue;
  const int64_t timeMs = ctx.nowMs;
  ctx.jobs->run([this, catalog, state, propagating, mainQueue, timeMs]() {
    auto snapshot = std::make_shared<Snapshot>();
    snapshot->timeMs = timeMs;
    {
      std::lock_guard<std::mutex> lock(catalog->mutex);
      snapshot->states.reserve(catalog->sats.size());
      for (Satellite& sat : catalog->sats) snapshot->states.push_back(propagate(sat, timeMs));
    }
    mainQueue->post([this, catalog, state, propagating, snapshot]() {
      *propagating = false;
      {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->alive) return;
      }
      if (catalog == catalog_) snapshot_ = snapshot;  // otherwise the catalogue moved on
    });
  });
}

void SatellitesLayer::update(const LayerContext& ctx) {
  requestGroups(ctx);
  schedulePropagation(ctx);

  if (snapshot_ && snapshot_->states.size() == catalog_->sats.size()) {
    if (entities_.size() != catalog_->sats.size()) {
      entities_.clear();
      entities_.reserve(catalog_->sats.size());
      for (size_t i = 0; i < catalog_->sats.size(); ++i) {
        // Names and ids never change after parsing, so reading them without the lock is safe.
        const Satellite& sat = catalog_->sats[i];
        const bool station = catalog_->groups[i] == "stations";
        Entity e;
        e.layer = id_;
        e.id = std::to_string(sat.noradId);
        e.title = sat.name;
        e.subtitle = station ? "Space station" : (catalog_->groups[i] == "gps-ops" || catalog_->groups[i] == "galileo" ? "Navigation satellite" : "Satellite");
        e.icon = Icon::Satellite;
        e.color = station ? Color::hex(0xffffff) : Color::hex(0x62c8ff);
        e.size = station ? 1.45f : 1.0f;
        e.record = static_cast<uint32_t>(i);
        entities_.push_back(std::move(e));
      }
    }
    // Between propagations, coast along the last velocity: over a second the
    // curvature of the orbit amounts to a few metres.
    const double dt = clampValue(static_cast<double>(ctx.nowMs - snapshot_->timeMs) / 1000.0, -5.0, 10.0);
    for (size_t i = 0; i < entities_.size(); ++i) {
      const SatelliteState& s = snapshot_->states[i];
      Entity& e = entities_[i];
      if (!s.ok) {
        e.ecef = {};  // decayed or unpropagatable: the app skips points at the origin
        continue;
      }
      e.ecef = s.positionEcef + s.velocityEcef * dt;
    }
  }

  int loaded = 0, failed = 0;
  for (const auto& group : groups_) {
    loaded += group->loaded ? 1 : 0;
    failed += group->failed ? 1 : 0;
  }
  if (!entities_.empty()) {
    health_ = LayerHealth::Live;
    status_ = withThousands(static_cast<int64_t>(entities_.size())) + " satellites";
  } else if (failed > 0 && loaded == 0) {
    health_ = LayerHealth::Error;
    status_ = "Orbital elements unavailable";
  } else {
    health_ = LayerHealth::Loading;
    status_ = "Loading orbital elements\xE2\x80\xA6";
  }
}

void SatellitesLayer::describe(const Entity& entity, const LayerContext& ctx, std::vector<Field>* fields) const {
  if (!catalog_ || entity.record >= catalog_->sats.size()) return;
  const Satellite& sat = catalog_->sats[entity.record];
  const LatLon at = ecefToGeodetic(entity.ecef);
  fields->push_back({"NORAD ID", std::to_string(sat.noradId)});
  if (!sat.intlDesignator.empty()) fields->push_back({"Designator", sat.intlDesignator});
  fields->push_back({"Altitude", withThousands(static_cast<int64_t>(std::lround(at.height / 1000.0))) + " km"});
  if (snapshot_ && entity.record < snapshot_->states.size()) {
    fields->push_back({"Speed", strFormat("%.2f km/s", length(snapshot_->states[entity.record].velocityEcef) / 1000.0)});
  }
  fields->push_back({"Period", strFormat("%.1f min", sat.periodMinutes())});
  fields->push_back({"Inclination", strFormat("%.2f\xC2\xB0", sat.inclinationDeg)});
  fields->push_back({"Over", formatLatLon(at.lat, at.lon)});
  const double ageDays = unixMsToJulian(ctx.nowMs) - sat.epochJd;
  fields->push_back({"Elements age", strFormat("%.1f days", ageDays)});
}

std::vector<Vec3d> SatellitesLayer::orbitFor(const Entity& entity, int64_t nowMs, int samples) const {
  if (!catalog_ || entity.record >= catalog_->sats.size()) return {};
  Satellite copy;
  {
    std::lock_guard<std::mutex> lock(catalog_->mutex);
    copy = catalog_->sats[entity.record];
  }
  return orbitRing(copy, nowMs, samples);
}

// ---- Earthquakes -------------------------------------------------------------------

bool parseUsgsFeed(const std::string& body, std::vector<QuakeRecord>* out) {
  JsonValue root;
  if (!parseJson(body, &root) || !root["features"].isArray()) return false;
  out->clear();
  for (const JsonValue& feature : root["features"].array()) {
    const JsonValue& coords = feature["geometry"]["coordinates"];
    const JsonValue& props = feature["properties"];
    if (coords.size() < 2 || !coords[0].isNumber() || !coords[1].isNumber()) continue;
    if (!props["mag"].isNumber()) continue;  // unreviewed events can lack a magnitude
    QuakeRecord q;
    q.id = feature["id"].stringOr("");
    q.place = props["place"].stringOr("Unknown location");
    q.url = props["url"].stringOr("");
    q.magnitude = props["mag"].number();
    q.lon = coords[0].number() * kDegToRad;
    q.lat = coords[1].number() * kDegToRad;
    q.depthKm = coords[2].number(0.0);
    q.timeMs = static_cast<int64_t>(props["time"].number(0.0));
    if (std::fabs(q.lat) > kPi / 2) continue;
    out->push_back(std::move(q));
  }
  return true;
}

EarthquakesLayer::EarthquakesLayer()
    : Layer(LayerId::Earthquakes, "Earthquakes", "Earthquakes in the past 24 hours, sized by magnitude", true) {
  attribution_ = "Earthquakes: USGS";
  baseSymbolSize_ = 30.0f;
}

void EarthquakesLayer::update(const LayerContext& ctx) {
  if (!fetcher_.inFlight() && ctx.nowSeconds - lastFetchSeconds_ >= 300.0) {
    lastFetchSeconds_ = ctx.nowSeconds;
    fetcher_.start(
        ctx, feedUrl, "", 0.0,
        [](const std::string& body) -> std::shared_ptr<void> {
          auto records = std::make_shared<std::vector<QuakeRecord>>();
          if (!parseUsgsFeed(body, records.get())) return nullptr;
          return records;
        },
        [this](std::shared_ptr<void> result, const std::string& error) {
          if (!result) {
            if (records_.empty()) {
              health_ = LayerHealth::Error;
              status_ = "Unavailable: " + error;
            }
            lastFetchSeconds_ -= 240.0;  // try again in a minute rather than five
            return;
          }
          records_ = std::move(*std::static_pointer_cast<std::vector<QuakeRecord>>(result));
          entities_.clear();
          for (size_t i = 0; i < records_.size(); ++i) {
            const QuakeRecord& q = records_[i];
            Entity e;
            e.layer = id_;
            e.id = q.id;
            e.title = strFormat("M %.1f", q.magnitude);
            e.subtitle = q.place;
            e.icon = Icon::Quake;
            e.color = q.magnitude >= 6.0 ? Color::hex(0xff5fa8) : Color::hex(0xe58fd0);
            e.size = static_cast<float>(clampValue(0.55 + q.magnitude * 0.24, 0.55, 2.4));
            e.lat = q.lat;
            e.lon = q.lon;
            e.ecef = geodeticToEcef(q.lat, q.lon, 0.0);
            e.record = static_cast<uint32_t>(i);
            entities_.push_back(std::move(e));
          }
          health_ = LayerHealth::Live;
          status_ = withThousands(static_cast<int64_t>(records_.size())) + " in the past day";
        });
  }
  if (records_.empty() && fetcher_.inFlight() && health_ != LayerHealth::Error) {
    health_ = LayerHealth::Loading;
    status_ = "Loading\xE2\x80\xA6";
  }
}

void EarthquakesLayer::describe(const Entity& entity, const LayerContext& ctx, std::vector<Field>* fields) const {
  if (entity.record >= records_.size()) return;
  const QuakeRecord& q = records_[entity.record];
  fields->push_back({"Magnitude", strFormat("%.1f", q.magnitude)});
  fields->push_back({"Where", q.place});
  fields->push_back({"When", formatUtc(q.timeMs) + " (" + formatAge(ctx.nowMs, q.timeMs) + ")"});
  fields->push_back({"Depth", strFormat("%.1f km", q.depthKm)});
  fields->push_back({"Position", formatLatLon(q.lat, q.lon)});
}

// ---- Bundled infrastructure ----------------------------------------------------------

std::vector<std::string> splitTsvLine(const std::string& line) {
  std::vector<std::string> columns;
  size_t start = 0;
  for (;;) {
    const size_t tab = line.find('\t', start);
    if (tab == std::string::npos) {
      std::string last = line.substr(start);
      if (!last.empty() && last.back() == '\r') last.pop_back();
      columns.push_back(std::move(last));
      return columns;
    }
    columns.push_back(line.substr(start, tab - start));
    start = tab + 1;
  }
}

namespace {

/** Read a data pack: the first line is "#col\tcol..."; returns false when missing. */
bool loadTsv(const std::string& path, std::vector<std::string>* header, std::vector<std::vector<std::string>>* rows) {
  std::string text;
  if (!readFile(path, &text)) return false;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    const std::string line = text.substr(start, end - start);
    start = end + 1;
    if (line.empty()) continue;
    if (line[0] == '#') {
      *header = splitTsvLine(line.substr(1));
      continue;
    }
    rows->push_back(splitTsvLine(line));
  }
  return true;
}

int columnIndex(const std::vector<std::string>& header, const char* name) {
  for (size_t i = 0; i < header.size(); ++i) {
    if (header[i] == name) return static_cast<int>(i);
  }
  return -1;
}

}  // namespace

StaticLayer::StaticLayer(LayerId id, std::string name, std::string description, std::string file, Icon icon,
                         Color color, double maxCameraRange, std::string attribution)
    : Layer(id, std::move(name), std::move(description), false), file_(std::move(file)), icon_(icon), color_(color) {
  maxCameraRange_ = maxCameraRange;
  attribution_ = std::move(attribution);
  baseSymbolSize_ = 22.0f;
}

void StaticLayer::update(const LayerContext& ctx) {
  if (loaded_) return;
  loaded_ = true;
  if (!ctx.paths || !loadTsv(ctx.paths->assetsDir + "/data/" + file_, &header_, &rows_)) {
    health_ = LayerHealth::Error;
    status_ = "Data pack missing";
    return;
  }
  const int nameCol = columnIndex(header_, "name"), latCol = columnIndex(header_, "lat"), lonCol = columnIndex(header_, "lon");
  const int sizeCol = columnIndex(header_, "size"), cityCol = columnIndex(header_, "city");
  const int operatorCol = columnIndex(header_, "operator"), iataCol = columnIndex(header_, "iata");
  if (nameCol < 0 || latCol < 0 || lonCol < 0) {
    health_ = LayerHealth::Error;
    status_ = "Data pack unreadable";
    return;
  }
  entities_.reserve(rows_.size());
  for (size_t i = 0; i < rows_.size(); ++i) {
    const std::vector<std::string>& row = rows_[i];
    const size_t needed = static_cast<size_t>(std::max(nameCol, std::max(latCol, lonCol))) + 1;
    if (row.size() < needed) continue;
    const auto column = [&row](int index) -> const std::string& {
      static const std::string kEmpty;
      return index >= 0 && static_cast<size_t>(index) < row.size() ? row[static_cast<size_t>(index)] : kEmpty;
    };
    Entity e;
    e.layer = id_;
    e.id = std::to_string(i);
    e.title = column(nameCol);
    if (!column(iataCol).empty()) e.title += " (" + column(iataCol) + ")";
    e.subtitle = !column(cityCol).empty() ? column(cityCol) : column(operatorCol);
    e.icon = icon_;
    e.color = color_;
    // Smaller airports get a smaller mark so the big hubs read first.
    const std::string& size = column(sizeCol);
    e.size = size == "medium" ? 0.7f : (size == "small" ? 0.55f : 1.0f);
    e.lat = std::strtod(column(latCol).c_str(), nullptr) * kDegToRad;
    e.lon = std::strtod(column(lonCol).c_str(), nullptr) * kDegToRad;
    e.ecef = geodeticToEcef(e.lat, e.lon, 0.0);
    e.record = static_cast<uint32_t>(i);
    entities_.push_back(std::move(e));
  }
  health_ = LayerHealth::Live;
  status_ = withThousands(static_cast<int64_t>(entities_.size())) + " sites";
}

void StaticLayer::describe(const Entity& entity, const LayerContext&, std::vector<Field>* fields) const {
  if (entity.record >= rows_.size()) return;
  const std::vector<std::string>& row = rows_[entity.record];
  static const std::pair<const char*, const char*> kLabels[] = {
      {"operator", "Operator"}, {"city", "City"},        {"country", "Country"},  {"iata", "IATA"},
      {"ident", "ICAO"},        {"size", "Size"},        {"elevationFt", "Elevation (ft)"}, {"heightM", "Height (m)"},
  };
  for (const auto& label : kLabels) {
    const int index = columnIndex(header_, label.first);
    if (index < 0 || static_cast<size_t>(index) >= row.size() || row[static_cast<size_t>(index)].empty()) continue;
    fields->push_back({label.second, row[static_cast<size_t>(index)]});
  }
  fields->push_back({"Position", formatLatLon(entity.lat, entity.lon)});
}

// ---- Places ------------------------------------------------------------------------

std::string foldForSearch(const std::string& utf8) {
  // Base letters for U+00C0..U+017F, so "Zurich" finds "Zürich" and "Lodz" finds "Łódź".
  static const char kLatin[] =
      "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTs"
      "aaaaaaaceeeeiiiidnooooo/ouuuuyty"
      "AaAaAaCcCcCcCcDd"
      "DdEeEeEeEeEeGgGg"
      "GgGgHhHhIiIiIiIi"
      "IiIiJjKkkLlLlLlL"
      "lLlNnNnNnnNnOoOo"
      "OoOoRrRrRrSsSsSs"
      "SsTtTtTtUuUuUuUu"
      "UuUuWwYyYZzZzZzs";
  std::string out;
  out.reserve(utf8.size());
  for (size_t i = 0; i < utf8.size();) {
    const size_t start = i;
    const uint32_t cp = nextCodepoint(utf8, &i);
    char c;
    if (cp < 0x80) c = static_cast<char>(cp);
    else if (cp >= 0xC0 && cp <= 0x17F) c = kLatin[cp - 0xC0];
    else {
      out.append(utf8, start, i - start);
      continue;
    }
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    out.push_back(c);
  }
  return out;
}

bool Gazetteer::load(const std::string& assetsDir) {
  std::vector<std::string> header;
  std::vector<std::vector<std::string>> rows;
  if (!loadTsv(assetsDir + "/data/cities.tsv", &header, &rows)) return false;
  cities_.reserve(rows.size());
  folded_.reserve(rows.size());
  for (const auto& row : rows) {
    if (row.size() < 5) continue;
    City city;
    city.name = row[0];
    city.lat = std::strtod(row[1].c_str(), nullptr) * kDegToRad;
    city.lon = std::strtod(row[2].c_str(), nullptr) * kDegToRad;
    city.population = std::strtoll(row[3].c_str(), nullptr, 10);
    city.country = row[4];
    folded_.push_back(foldForSearch(city.name));
    cities_.push_back(std::move(city));
  }
  return !cities_.empty();
}

std::vector<const City*> Gazetteer::search(const std::string& query, size_t limit) const {
  std::vector<const City*> results;
  const std::string q = foldForSearch(trimCopy(query));
  if (q.empty()) return results;
  std::vector<const City*> contains;
  for (size_t i = 0; i < cities_.size(); ++i) {
    const size_t at = folded_[i].find(q);
    if (at == std::string::npos) continue;
    if (at == 0) {
      results.push_back(&cities_[i]);
      if (results.size() >= limit) return results;
    } else if (contains.size() < limit) {
      contains.push_back(&cities_[i]);
    }
  }
  for (const City* city : contains) {
    if (results.size() >= limit) break;
    results.push_back(city);
  }
  return results;
}

const City* Gazetteer::nearest(double lat, double lon, double maxDistanceM, int64_t minPopulation) const {
  const City* best = nullptr;
  double bestDistance = maxDistanceM;
  const double maxLatDelta = maxDistanceM / kEarthMeanRadius;
  for (const City& city : cities_) {
    if (city.population < minPopulation) break;  // sorted largest first
    if (std::fabs(city.lat - lat) > maxLatDelta) continue;
    const double d = haversineM(lat, lon, city.lat, city.lon);
    if (d < bestDistance) {
      bestDistance = d;
      best = &city;
    }
  }
  return best;
}

}  // namespace omni
