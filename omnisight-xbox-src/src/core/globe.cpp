#include "core/globe.h"

#include <algorithm>
#include <atomic>
#include <mutex>

#include "core/fileio.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace omni {

namespace {

constexpr int kMaxSelectedTiles = 700;
constexpr double kRetrySeconds = 20.0;
constexpr uint64_t kMeshIdleFrames = 900;

int gridSegments(int z) {
  // Low levels span tens of degrees: they need more segments to keep the limb round.
  return z < 5 ? 32 : 16;
}

}  // namespace

bool decodeImage(const std::string& bytes, std::vector<uint8_t>* rgba, int* width, int* height) {
  int w = 0, h = 0, channels = 0;
  stbi_uc* data = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()),
                                        &w, &h, &channels, 4);
  if (!data) return false;
  rgba->assign(data, data + static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  stbi_image_free(data);
  *width = w;
  *height = h;
  return true;
}

Frustum::Frustum(const Mat4& vp) {
  const auto row = [&](int r, double sign, int base, int i) { return vp.m[base][i] + sign * vp.m[r][i]; };
  for (int i = 0; i < 4; ++i) {
    planes[0][i] = row(0, +1, 3, i);   // left
    planes[1][i] = row(0, -1, 3, i);   // right
    planes[2][i] = row(1, +1, 3, i);   // bottom
    planes[3][i] = row(1, -1, 3, i);   // top
    planes[4][i] = vp.m[2][i];         // near (clip z >= 0)
    planes[5][i] = row(2, -1, 3, i);   // far
  }
  for (auto& p : planes) {
    const double len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    if (len > 0) {
      for (double& v : p) v /= len;
    }
  }
}

bool Frustum::intersectsSphere(const Vec3d& c, double radius) const {
  for (const auto& p : planes) {
    if (p[0] * c.x + p[1] * c.y + p[2] * c.z + p[3] < -radius) return false;
  }
  return true;
}

void buildTileMesh(const TileId& id, const Vec3d& origin, std::vector<GlobeVertex>* vertices,
                   std::vector<uint16_t>* indices) {
  const int n = gridSegments(id.z);
  const TileBounds b = tileBounds(id);
  const double tiles = static_cast<double>(1u << id.z);
  vertices->clear();
  indices->clear();
  vertices->reserve(static_cast<size_t>((n + 1) * (n + 1) + 4 * (n + 1)));

  const auto surface = [&](double u, double v, double drop) {
    const double lon = lerp(b.west, b.east, u);
    const double lat = mercatorYToLat((id.y + v) / tiles);
    const Vec3d p = geodeticToEcef(lat, lon, -drop) - origin;
    return GlobeVertex{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z),
                       static_cast<float>(u), static_cast<float>(v)};
  };

  for (int j = 0; j <= n; ++j) {
    for (int i = 0; i <= n; ++i) vertices->push_back(surface(static_cast<double>(i) / n, static_cast<double>(j) / n, 0.0));
  }
  for (int j = 0; j < n; ++j) {
    for (int i = 0; i < n; ++i) {
      const uint16_t a = static_cast<uint16_t>(j * (n + 1) + i);
      const uint16_t c = static_cast<uint16_t>(a + n + 1);
      for (uint16_t k : {a, static_cast<uint16_t>(a + 1), c, static_cast<uint16_t>(a + 1), static_cast<uint16_t>(c + 1), c}) {
        indices->push_back(k);
      }
    }
  }

  // Skirt: neighbouring tiles of different levels approximate the curve with
  // different chords, which leaves hairline gaps. A short wall hanging from
  // each edge hides them.
  const double width = kTwoPi * kWgs84A / tiles;
  const double drop = width * 0.03;
  const auto addSkirt = [&](bool alongU, double fixed) {
    const uint16_t base = static_cast<uint16_t>(vertices->size());
    for (int k = 0; k <= n; ++k) {
      const double t = static_cast<double>(k) / n;
      vertices->push_back(alongU ? surface(t, fixed, drop) : surface(fixed, t, drop));
    }
    for (int k = 0; k < n; ++k) {
      const uint16_t top0 = alongU ? static_cast<uint16_t>((fixed > 0.5 ? n : 0) * (n + 1) + k)
                                   : static_cast<uint16_t>(k * (n + 1) + (fixed > 0.5 ? n : 0));
      const uint16_t top1 = alongU ? static_cast<uint16_t>(top0 + 1) : static_cast<uint16_t>(top0 + n + 1);
      const uint16_t bottom0 = static_cast<uint16_t>(base + k);
      const uint16_t bottom1 = static_cast<uint16_t>(base + k + 1);
      for (uint16_t idx : {top0, top1, bottom0, top1, bottom1, bottom0}) indices->push_back(idx);
    }
  };
  addSkirt(true, 0.0);
  addSkirt(true, 1.0);
  addSkirt(false, 0.0);
  addSkirt(false, 1.0);
}

struct GlobeTiles::Shared {
  std::mutex mutex;
  bool alive = true;          // guarded by mutex: cleared when the owner is destroyed
  GlobeTiles* owner = nullptr;  // main thread only
  std::atomic<int> loading{0};
};

GlobeTiles::GlobeTiles(IRenderer* renderer, IHttpClient* http, JobSystem* jobs, MainQueue* mainQueue,
                       const DeviceProfile& profile, const StoragePaths& paths, GlobeConfig config)
    : renderer_(renderer), http_(http), jobs_(jobs), mainQueue_(mainQueue), profile_(profile), paths_(paths),
      config_(std::move(config)), shared_(std::make_shared<Shared>()) {
  shared_->owner = this;
  // Open ocean, shown until the first imagery arrives.
  const uint8_t ocean[4] = {11, 26, 42, 255};
  placeholderTexture_ = renderer_->createTexture(1, 1, ocean);
  buildPolarCaps();
  // Keep the on-disk imagery cache within its budget: once per launch, off the main thread.
  if (config_.diskCache && !paths_.cacheDir.empty()) {
    const std::string directory = paths_.cacheDir + "/tiles";
    const uint64_t budget = profile_.diskCacheBytes;
    jobs_->run([directory, budget]() { trimDirectory(directory, budget); });
  }
}

GlobeTiles::~GlobeTiles() {
  {
    std::lock_guard<std::mutex> lock(shared_->mutex);
    shared_->alive = false;
    shared_->owner = nullptr;
  }
  for (auto& kv : tiles_) {
    if (kv.second.mesh) renderer_->destroyMesh(kv.second.mesh);
    if (kv.second.texture) renderer_->destroyTexture(kv.second.texture);
  }
  for (MeshId m : {northCapMesh_, southCapMesh_}) {
    if (m) renderer_->destroyMesh(m);
  }
  for (TextureId t : {placeholderTexture_, northCapTexture_, southCapTexture_}) {
    if (t) renderer_->destroyTexture(t);
  }
}

void GlobeTiles::buildPolarCaps() {
  // Web Mercator stops at about 85.05 degrees; close the globe with plain caps
  // in the colour the imagery has there (sea ice in the north, ice sheet in the south).
  const uint8_t north[4] = {198, 212, 222, 255};
  const uint8_t south[4] = {232, 238, 242, 255};
  northCapTexture_ = renderer_->createTexture(1, 1, north);
  southCapTexture_ = renderer_->createTexture(1, 1, south);
  for (int pole = 0; pole < 2; ++pole) {
    const double sign = pole == 0 ? 1.0 : -1.0;
    const Vec3d origin = geodeticToEcef(sign * kPi / 2, 0.0, 0.0);
    constexpr int kLon = 64, kRings = 4;
    std::vector<GlobeVertex> vertices;
    std::vector<uint16_t> indices;
    for (int r = 0; r <= kRings; ++r) {
      // Start a hair inside the Mercator edge so the cap tucks under the tiles.
      const double lat = sign * lerp(kMercatorMaxLat - 0.002, kPi / 2, static_cast<double>(r) / kRings);
      for (int i = 0; i <= kLon; ++i) {
        const double lon = -kPi + kTwoPi * i / kLon;
        const Vec3d p = geodeticToEcef(lat, lon, -200.0) - origin;
        vertices.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z), 0.5f, 0.5f});
      }
    }
    for (int r = 0; r < kRings; ++r) {
      for (int i = 0; i < kLon; ++i) {
        const uint16_t a = static_cast<uint16_t>(r * (kLon + 1) + i);
        const uint16_t c = static_cast<uint16_t>(a + kLon + 1);
        for (uint16_t k : {a, static_cast<uint16_t>(a + 1), c, static_cast<uint16_t>(a + 1), static_cast<uint16_t>(c + 1), c}) {
          indices.push_back(k);
        }
      }
    }
    const MeshId mesh = renderer_->createMesh(vertices.data(), vertices.size(), indices.data(), indices.size());
    if (pole == 0) {
      northCapMesh_ = mesh;
      northCapOrigin_ = origin;
    } else {
      southCapMesh_ = mesh;
      southCapOrigin_ = origin;
    }
  }
}

std::string GlobeTiles::tileUrl(const TileId& id) const {
  std::string url = config_.urlTemplate;
  const auto replace = [&url](const char* token, uint32_t value) {
    const size_t at = url.find(token);
    if (at != std::string::npos) url.replace(at, 3, std::to_string(value));
  };
  replace("{z}", id.z);
  replace("{x}", id.x);
  replace("{y}", id.y);
  return url;
}

GlobeTiles::TileEntry& GlobeTiles::entry(const TileId& id) {
  const auto found = tiles_.find(id);
  if (found != tiles_.end()) return found->second;
  TileEntry tile;
  tile.id = id;
  const TileBounds b = tileBounds(id);
  const double midLat = (b.north + b.south) * 0.5, midLon = (b.west + b.east) * 0.5;
  tile.origin = geodeticToEcef(midLat, midLon, 0.0);
  const double lats[3] = {b.north, midLat, b.south};
  const double lons[3] = {b.west, midLon, b.east};
  int k = 0;
  for (double lat : lats) {
    for (double lon : lons) {
      tile.samples[k] = geodeticToEcef(lat, lon, 0.0);
      tile.radius = std::max(tile.radius, length(tile.samples[k] - tile.origin));
      ++k;
    }
  }
  tile.radius *= 1.02;
  tile.widthMetres = kTwoPi * kWgs84A * std::cos(midLat) / static_cast<double>(1u << id.z);
  tile.pinned = id.z <= config_.minLevel;
  return tiles_.emplace(id, tile).first->second;
}

void GlobeTiles::ensureMesh(TileEntry& tile) {
  if (tile.mesh) return;
  std::vector<GlobeVertex> vertices;
  std::vector<uint16_t> indices;
  buildTileMesh(tile.id, tile.origin, &vertices, &indices);
  tile.mesh = renderer_->createMesh(vertices.data(), vertices.size(), indices.data(), indices.size());
}

void GlobeTiles::selectRecursive(const TileId& id, const ViewState& view, const Frustum& frustum, int depthBudget) {
  if (static_cast<int>(selected_.size()) >= kMaxSelectedTiles) return;
  TileEntry& tile = entry(id);
  const Vec3d rel = tile.origin - view.eye;

  if (id.z >= 2) {
    if (!frustum.intersectsSphere(rel, tile.radius)) return;
    // Hidden only when every sample is below the horizon. The samples are
    // lifted slightly so a tile lying exactly on the limb is kept. The corners
    // alone are not enough: from low altitude a large tile can have all nine
    // fixed samples beyond the horizon while the camera hovers over its
    // middle, so the point of the tile nearest the eye is tested first.
    const TileBounds bounds = tileBounds(id);
    const double midLon = (bounds.west + bounds.east) * 0.5, halfLon = (bounds.east - bounds.west) * 0.5;
    const double nearLon = midLon + clampValue(wrapPi(eyeLon_ - midLon), -halfLon, halfLon);
    const double nearLat = clampValue(eyeLat_, bounds.south, bounds.north);
    bool anyVisible = !isOccludedByEarth(view.eye, geodeticToEcef(nearLat, nearLon, 0.0) * 1.0005);
    for (const Vec3d& s : tile.samples) {
      if (anyVisible) break;
      if (!isOccludedByEarth(view.eye, s * 1.0005)) {
        anyVisible = true;
        break;
      }
    }
    if (!anyVisible) return;
  }

  bool refine = id.z < config_.minLevel;
  if (!refine && id.z < config_.maxLevel && depthBudget > 0) {
    const double distance = std::max(length(rel) - tile.radius, std::max(view.eyeAltitude, 1.0));
    const double texel = tile.widthMetres / 256.0;
    const double errorPx = texel / view.metresPerPixelAt(distance);
    refine = errorPx > profile_.tileErrorThresholdPx;
  }
  if (refine) {
    for (int i = 0; i < 4; ++i) selectRecursive(id.child(i), view, frustum, depthBudget - 1);
    return;
  }
  selected_.push_back(id);
}

void GlobeTiles::update(const ViewState& view, double nowSeconds, FrameScene* scene) {
  ++frame_;
  selected_.clear();
  wanted_.clear();
  stats_ = {};

  const Frustum frustum(view.viewProj);
  const LatLon eye = ecefToGeodetic(view.eye);
  eyeLat_ = eye.lat;
  eyeLon_ = eye.lon;
  selectRecursive({0, 0, 0}, view, frustum, config_.maxLevel);

  // Root tiles are always wanted: they are every other tile's last-resort image.
  if (frame_ == 1) {
    const uint32_t n = 1u << config_.minLevel;
    for (uint32_t y = 0; y < n; ++y) {
      for (uint32_t x = 0; x < n; ++x) requestImage(entry({static_cast<uint8_t>(config_.minLevel), x, y}), 1e9);
    }
  }

  for (const TileId& id : selected_) {
    TileEntry& tile = entry(id);
    ensureMesh(tile);
    tile.lastUsedFrame = frame_;

    TileDraw draw;
    draw.mesh = tile.mesh;
    draw.originRelEye = Vec3f(tile.origin - view.eye);
    draw.texture = placeholderTexture_;

    // Own image, or the nearest ancestor that has one.
    TileId cursor = id;
    for (int up = 0;; ++up) {
      const auto found = tiles_.find(cursor);
      if (found != tiles_.end() && found->second.image == ImageState::Ready) {
        found->second.lastUsedFrame = frame_;
        draw.texture = found->second.texture;
        const double span = static_cast<double>(1u << up);
        draw.uvScale = static_cast<float>(1.0 / span);
        draw.uvOffsetU = static_cast<float>((id.x & ((1u << up) - 1u)) / span);
        draw.uvOffsetV = static_cast<float>((id.y & ((1u << up) - 1u)) / span);
        if (up == 0) ++stats_.withOwnImage;
        break;
      }
      if (cursor.z == 0) break;
      cursor = cursor.parent();
    }
    scene->tiles.push_back(draw);

    if (tile.image == ImageState::None || (tile.image == ImageState::Failed && nowSeconds >= tile.retryAt)) {
      // Coarse first (they cover the most screen), then nearest.
      requestImage(tile, -static_cast<double>(id.z) - length(tile.origin - view.eye) * 1e-9);
    }
    if (tile.image == ImageState::Failed) ++stats_.failed;
  }

  // Polar caps.
  for (int pole = 0; pole < 2; ++pole) {
    const Vec3d origin = pole == 0 ? northCapOrigin_ : southCapOrigin_;
    if (isOccludedByEarth(view.eye, origin * 1.0005) && view.eyeAltitude < 2.0e6) continue;
    TileDraw draw;
    draw.mesh = pole == 0 ? northCapMesh_ : southCapMesh_;
    draw.texture = pole == 0 ? northCapTexture_ : southCapTexture_;
    draw.originRelEye = Vec3f(origin - view.eye);
    scene->tiles.push_back(draw);
  }

  startLoads(nowSeconds);
  evict();

  stats_.drawn = static_cast<int>(selected_.size());
  stats_.loading = shared_->loading.load();
  for (const auto& kv : tiles_) {
    if (kv.second.texture) ++stats_.texturesHeld;
  }
}

void GlobeTiles::requestImage(TileEntry& tile, double priority) {
  if (tile.image == ImageState::Loading || tile.image == ImageState::Ready) return;
  wanted_.push_back({tile.id, priority});
}

void GlobeTiles::startLoads(double nowSeconds) {
  (void)nowSeconds;
  std::sort(wanted_.begin(), wanted_.end(), [](const Wanted& a, const Wanted& b) { return a.priority > b.priority; });
  for (const Wanted& want : wanted_) {
    if (shared_->loading.load() >= profile_.maxConcurrentTileFetches) break;
    TileEntry& tile = entry(want.id);
    if (tile.image == ImageState::Loading || tile.image == ImageState::Ready) continue;
    tile.image = ImageState::Loading;
    shared_->loading.fetch_add(1);

    const TileId id = want.id;
    const std::string url = tileUrl(id);
    const std::string cachePath =
        config_.diskCache && !paths_.cacheDir.empty()
            ? paths_.cacheDir + "/tiles/" + std::to_string(id.z) + "/" + std::to_string(id.x) + "/" + std::to_string(id.y) + ".img"
            : std::string();
    std::shared_ptr<Shared> shared = shared_;
    IHttpClient* http = http_;
    JobSystem* jobs = jobs_;
    MainQueue* mainQueue = mainQueue_;

    // Runs on the main thread: hand the decoded pixels (or the failure) to the tile.
    const auto finish = [shared, id, mainQueue](bool ok, std::vector<uint8_t> rgba, int w, int h) {
      mainQueue->post([shared, id, ok, rgba = std::move(rgba), w, h]() {
        shared->loading.fetch_sub(1);
        GlobeTiles* self = shared->owner;
        if (!self) return;
        TileEntry& loaded = self->entry(id);
        if (ok) {
          loaded.texture = self->renderer_->createTexture(w, h, rgba.data());
          loaded.image = ImageState::Ready;
        } else {
          loaded.image = ImageState::Failed;
          loaded.retryAt = 1e300;  // replaced with a real time on the next update
        }
      });
    };

    jobs->run([shared, url, cachePath, http, jobs, finish]() {
      std::string bytes;
      std::vector<uint8_t> rgba;
      int w = 0, h = 0;
      if (!cachePath.empty() && readFile(cachePath, &bytes) && decodeImage(bytes, &rgba, &w, &h)) {
        finish(true, std::move(rgba), w, h);
        return;
      }
      http->get(url, [shared, cachePath, jobs, finish](HttpResponse&& response) {
        std::lock_guard<std::mutex> lock(shared->mutex);
        if (!shared->alive) {
          shared->loading.fetch_sub(1);
          return;
        }
        if (!response.ok()) {
          finish(false, {}, 0, 0);
          return;
        }
        jobs->run([cachePath, finish, body = std::move(response.body)]() {
          std::vector<uint8_t> pixels;
          int pixelWidth = 0, pixelHeight = 0;
          if (!decodeImage(body, &pixels, &pixelWidth, &pixelHeight)) {
            finish(false, {}, 0, 0);
            return;
          }
          if (!cachePath.empty()) writeFile(cachePath, body);
          finish(true, std::move(pixels), pixelWidth, pixelHeight);
        });
      });
    });
  }

  // Give freshly failed tiles a real retry time.
  for (auto& kv : tiles_) {
    if (kv.second.image == ImageState::Failed && kv.second.retryAt > 1e299) kv.second.retryAt = nowSeconds + kRetrySeconds;
  }
}

void GlobeTiles::evict() {
  int textures = 0;
  for (const auto& kv : tiles_) {
    if (kv.second.texture) ++textures;
  }
  if (textures > profile_.tileCacheCapacity) {
    std::vector<TileEntry*> candidates;
    for (auto& kv : tiles_) {
      TileEntry& t = kv.second;
      if (t.texture && !t.pinned && t.lastUsedFrame != frame_) candidates.push_back(&t);
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const TileEntry* a, const TileEntry* b) { return a->lastUsedFrame < b->lastUsedFrame; });
    // Drop a batch beyond the limit so eviction does not run every frame.
    int toDrop = textures - profile_.tileCacheCapacity + profile_.tileCacheCapacity / 8;
    for (TileEntry* t : candidates) {
      if (toDrop-- <= 0) break;
      renderer_->destroyTexture(t->texture);
      t->texture = 0;
      t->image = ImageState::None;
    }
  }
  // Meshes are cheap to rebuild; release those not drawn for a while, and
  // forget tiles that hold nothing at all.
  for (auto it = tiles_.begin(); it != tiles_.end();) {
    TileEntry& t = it->second;
    const bool idle = frame_ - t.lastUsedFrame > kMeshIdleFrames;
    if (idle && t.mesh) {
      renderer_->destroyMesh(t.mesh);
      t.mesh = 0;
    }
    if (idle && !t.mesh && !t.texture && t.image != ImageState::Loading && !t.pinned) {
      it = tiles_.erase(it);
    } else {
      ++it;
    }
  }
}

}  // namespace omni
