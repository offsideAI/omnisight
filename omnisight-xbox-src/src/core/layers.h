// Data layers: everything drawn on the globe besides the imagery.
//
// A layer owns a list of entities (a point on or above the Earth with an icon
// and a name) and keeps it current — by polling a public source, by
// propagating orbits, or by loading a bundled data pack once. The app culls,
// draws and hit-tests entities the same way for every layer.
#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/atlas.h"
#include "core/camera.h"
#include "core/orbit.h"
#include "core/services.h"

namespace omni {

enum class LayerId : int {
  Flights = 0,
  Military,
  Satellites,
  Earthquakes,
  Airports,
  Datacenters,
  Dams,
  Count,
};

struct Entity {
  std::string id;        // stable within its layer
  std::string title;     // callsign, satellite name, place
  std::string subtitle;  // one line of context
  LayerId layer = LayerId::Flights;
  Icon icon = Icon::Dot;
  Color color;
  float size = 1.0f;     // multiplier on the layer's base symbol size
  double lat = 0, lon = 0, altitude = 0;  // radians, radians, metres above the ellipsoid
  Vec3d ecef;
  /** Direction of travel, degrees clockwise from north; NaN when not applicable. */
  float headingDeg = NAN;
  /** Index into the layer's own records, for `describe`. */
  uint32_t record = 0;
};

/** One labelled value on an entity's card. */
struct Field {
  std::string label, value;
};

struct LayerContext {
  int64_t nowMs = 0;       // wall clock, UTC
  double nowSeconds = 0;   // monotonic app time
  CameraPose camera;
  IHttpClient* http = nullptr;
  JobSystem* jobs = nullptr;
  MainQueue* mainQueue = nullptr;
  const StoragePaths* paths = nullptr;
};

enum class LayerHealth { Off, Loading, Live, Idle, Error };

/**
 * Lets callbacks from other threads find out that the object that started them
 * is gone. The owner holds the scope; callbacks hold `state`.
 */
class AsyncScope {
 public:
  struct State {
    std::mutex mutex;
    bool alive = true;
  };
  AsyncScope() : state(std::make_shared<State>()) {}
  ~AsyncScope() {
    std::lock_guard<std::mutex> lock(state->mutex);
    state->alive = false;
  }
  AsyncScope(const AsyncScope&) = delete;
  AsyncScope& operator=(const AsyncScope&) = delete;

  std::shared_ptr<State> state;
};

/** Fetch a URL, parse it on a worker, and deliver the result on the main thread. */
class Fetcher {
 public:
  /** Worker thread. Return null when the body is not what was expected. */
  using Parse = std::function<std::shared_ptr<void>(const std::string& body)>;
  /** Main thread. `result` is null on failure, with `error` saying why. */
  using Deliver = std::function<void(std::shared_ptr<void> result, const std::string& error)>;

  /**
   * Start a fetch unless one is already running. With a `cacheFile`, a copy
   * younger than `cacheTtlSeconds` is used instead of the network, and a stale
   * copy is used when the network fails.
   */
  void start(const LayerContext& ctx, const std::string& url, const std::string& cacheFile, double cacheTtlSeconds,
             Parse parse, Deliver deliver);
  bool inFlight() const { return *inFlight_; }

 private:
  AsyncScope scope_;
  std::shared_ptr<bool> inFlight_ = std::make_shared<bool>(false);  // main thread only
};

class Layer {
 public:
  Layer(LayerId id, std::string name, std::string description, bool enabledByDefault)
      : id_(id), name_(std::move(name)), description_(std::move(description)), enabled_(enabledByDefault) {}
  virtual ~Layer() = default;

  LayerId id() const { return id_; }
  const std::string& name() const { return name_; }
  const std::string& description() const { return description_; }
  bool enabled() const { return enabled_; }
  virtual void setEnabled(bool enabled) { enabled_ = enabled; }

  /** Called every frame while enabled. */
  virtual void update(const LayerContext& ctx) = 0;
  /** The card for one of this layer's entities. */
  virtual void describe(const Entity& entity, const LayerContext& ctx, std::vector<Field>* fields) const = 0;
  /** True while a request the current view is waiting on is in flight. */
  virtual bool busy() const { return false; }

  const std::vector<Entity>& entities() const { return entities_; }
  LayerHealth health() const { return enabled_ ? health_ : LayerHealth::Off; }
  /** A short line for the layer list: "412 aircraft", "Zoom in to load flights". */
  const std::string& status() const { return status_; }
  /** Symbols are hidden when the camera is farther than this (metres); 0 means always shown. */
  double maxCameraRange() const { return maxCameraRange_; }
  float baseSymbolSize() const { return baseSymbolSize_; }
  const std::string& attribution() const { return attribution_; }

 protected:
  LayerId id_;
  std::string name_, description_;
  bool enabled_;
  std::vector<Entity> entities_;
  LayerHealth health_ = LayerHealth::Idle;
  std::string status_;
  double maxCameraRange_ = 0;
  float baseSymbolSize_ = 26.0f;  // virtual units (1080p)
  std::string attribution_;
};

// ---- Flights (adsb.lol) ------------------------------------------------------------

struct AircraftRecord {
  std::string hex, callsign, registration, type, squawk, category;
  double lat = 0, lon = 0;        // radians, as reported
  double altitudeM = 0;
  bool onGround = false;
  double groundSpeedMps = 0;
  double trackDeg = NAN;
  double verticalRateMps = 0;
  double sampleSeconds = 0;       // app time the position was valid at
  bool military = false;
};

/** Parse an adsb.lol v2 response. `receivedSeconds` is the app time it arrived. Returns false on bad JSON. */
bool parseAdsbResponse(const std::string& body, double receivedSeconds, bool military, std::vector<AircraftRecord>* out);

class FlightsLayer : public Layer {
 public:
  /** `military` selects the worldwide military feed instead of the around-the-view query. */
  explicit FlightsLayer(bool military);
  void update(const LayerContext& ctx) override;
  void describe(const Entity& entity, const LayerContext& ctx, std::vector<Field>* fields) const override;
  bool busy() const override { return fetcher_.inFlight() && records_.empty(); }
  void setEnabled(bool enabled) override;

  /** Base URL of the provider; tests point it at fixtures. */
  std::string apiBase = "https://api.adsb.lol";

 private:
  void rebuildEntities(const LayerContext& ctx);

  bool military_;
  Fetcher fetcher_;
  std::vector<AircraftRecord> records_;
  double lastFetchSeconds_ = -1e9;
  double queryLat_ = 0, queryLon_ = 0;
  bool haveQuery_ = false;
  std::string lastError_;
};

// ---- Satellites (CelesTrak + SGP4) ---------------------------------------------------

enum class SatelliteSet : int { Essentials = 0, Extended = 1, AllActive = 2, Count = 3 };
const char* satelliteSetName(SatelliteSet set);

class SatellitesLayer : public Layer {
 public:
  SatellitesLayer();
  void update(const LayerContext& ctx) override;
  void describe(const Entity& entity, const LayerContext& ctx, std::vector<Field>* fields) const override;
  bool busy() const override;

  SatelliteSet set() const { return set_; }
  void setSet(SatelliteSet set);

  /** The orbit of one satellite as a ring of ECEF points; empty when unknown. Main thread. */
  std::vector<Vec3d> orbitFor(const Entity& entity, int64_t nowMs, int samples) const;

  std::string apiBase = "https://celestrak.org";

 private:
  struct Catalog {
    std::mutex mutex;  // held by whoever propagates
    std::vector<Satellite> sats;
    std::vector<std::string> groups;  // parallel to sats: which group each came from
  };
  struct Snapshot {
    int64_t timeMs = 0;
    std::vector<SatelliteState> states;
  };
  struct Group {
    const char* id;
    Fetcher fetcher;
    bool loaded = false;
    bool failed = false;
    double retryAt = 0;
  };

  void requestGroups(const LayerContext& ctx);
  void mergeGroup(const std::string& group, std::vector<Satellite> sats);
  void schedulePropagation(const LayerContext& ctx);

  SatelliteSet set_ = SatelliteSet::Essentials;
  std::vector<std::unique_ptr<Group>> groups_;
  std::shared_ptr<Catalog> catalog_;
  std::shared_ptr<Snapshot> snapshot_;
  AsyncScope scope_;
  std::shared_ptr<bool> propagating_ = std::make_shared<bool>(false);
  double lastPropagateSeconds_ = -1e9;
  bool catalogChanged_ = false;
};

// ---- Earthquakes (USGS) --------------------------------------------------------------

struct QuakeRecord {
  std::string id, place, url;
  double magnitude = 0, lat = 0, lon = 0, depthKm = 0;
  int64_t timeMs = 0;
};

bool parseUsgsFeed(const std::string& body, std::vector<QuakeRecord>* out);

class EarthquakesLayer : public Layer {
 public:
  EarthquakesLayer();
  void update(const LayerContext& ctx) override;
  void describe(const Entity& entity, const LayerContext& ctx, std::vector<Field>* fields) const override;
  bool busy() const override { return fetcher_.inFlight() && records_.empty(); }

  std::string feedUrl = "https://earthquake.usgs.gov/earthquakes/feed/v1.0/summary/all_day.geojson";

 private:
  Fetcher fetcher_;
  std::vector<QuakeRecord> records_;
  double lastFetchSeconds_ = -1e9;
};

// ---- Bundled infrastructure ------------------------------------------------------------

/** Split one line of a data pack into its tab-separated columns. */
std::vector<std::string> splitTsvLine(const std::string& line);

class StaticLayer : public Layer {
 public:
  /** `file` is a TSV under assets/data whose first columns are documented in tools/build_data.py. */
  StaticLayer(LayerId id, std::string name, std::string description, std::string file, Icon icon, Color color,
              double maxCameraRange, std::string attribution);
  void update(const LayerContext& ctx) override;
  void describe(const Entity& entity, const LayerContext& ctx, std::vector<Field>* fields) const override;

 private:
  std::string file_;
  Icon icon_;
  Color color_;
  bool loaded_ = false;
  std::vector<std::vector<std::string>> rows_;
  std::vector<std::string> header_;
};

// ---- Places (search and labels) ---------------------------------------------------------

struct City {
  std::string name, country;
  double lat = 0, lon = 0;  // radians
  int64_t population = 0;
};

class Gazetteer {
 public:
  /** Load assets/data/cities.tsv (largest first). Returns false when the pack is missing. */
  bool load(const std::string& assetsDir);
  const std::vector<City>& cities() const { return cities_; }
  /** Case-insensitive search: names starting with the query first, then names containing it; each by population. */
  std::vector<const City*> search(const std::string& query, size_t limit) const;
  /** The nearest city of at least `minPopulation` within `maxDistanceM`, or null. */
  const City* nearest(double lat, double lon, double maxDistanceM, int64_t minPopulation = 0) const;

 private:
  std::vector<City> cities_;
  std::vector<std::string> folded_;  // lower-cased, accent-stripped names for matching
};

/** Lower-case ASCII and strip the accents of Latin letters, for forgiving search. */
std::string foldForSearch(const std::string& utf8);

}  // namespace omni
