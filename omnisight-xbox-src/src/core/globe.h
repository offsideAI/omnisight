// The imagery globe: a Web Mercator quadtree draped on the WGS84 ellipsoid.
//
// Each frame `update` walks the quadtree from the root tiles, keeps the tiles
// whose imagery would otherwise look blurry at the current view (screen-space
// error), drops what the horizon or the view frustum hides, and emits one draw
// per kept tile. A tile whose own image has not arrived yet borrows the
// matching part of its nearest loaded ancestor, so the globe never shows holes.
//
// Loading is asynchronous: disk cache, then network, then JPEG decode on a
// worker, then texture creation on the main thread.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/camera.h"
#include "core/geo.h"
#include "core/services.h"
#include "render/scene.h"

namespace omni {

struct GlobeConfig {
  /** {z}, {x}, {y} are replaced. Esri World Imagery is keyless and is the web client's default base map. */
  std::string urlTemplate =
      "https://services.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}";
  std::string attribution = "Imagery: Esri, Maxar, Earthstar Geographics, and the GIS User Community";
  int minLevel = 2;   // root tiles: always subdivided at least this far
  int maxLevel = 18;
  bool diskCache = true;
};

struct GlobeStats {
  int drawn = 0;          // tiles drawn this frame
  int withOwnImage = 0;   // of those, how many used their own image (not an ancestor's)
  int loading = 0;        // fetches or decodes in flight
  int texturesHeld = 0;
  int failed = 0;
};

/** Decode a JPEG or PNG to tightly packed RGBA8. Returns false on bad data. */
bool decodeImage(const std::string& bytes, std::vector<uint8_t>* rgba, int* width, int* height);

/** Six planes of a view frustum in eye-relative world space, normals pointing inward. */
struct Frustum {
  double planes[6][4];
  explicit Frustum(const Mat4& viewProj);
  bool intersectsSphere(const Vec3d& centreRelEye, double radius) const;
};

class GlobeTiles {
 public:
  GlobeTiles(IRenderer* renderer, IHttpClient* http, JobSystem* jobs, MainQueue* mainQueue,
             const DeviceProfile& profile, const StoragePaths& paths, GlobeConfig config = {});
  ~GlobeTiles();
  GlobeTiles(const GlobeTiles&) = delete;
  GlobeTiles& operator=(const GlobeTiles&) = delete;

  /** Select tiles for this view, append their draws to `scene`, and schedule loads. */
  void update(const ViewState& view, double nowSeconds, FrameScene* scene);

  const GlobeStats& stats() const { return stats_; }
  const GlobeConfig& config() const { return config_; }
  /** True while any tile wanted by the last frame is still loading. */
  bool busy() const { return stats_.loading > 0; }

  std::string tileUrl(const TileId& id) const;

  /** The tiles the last `update` chose, for tests and diagnostics. */
  const std::vector<TileId>& selected() const { return selected_; }

 private:
  enum class ImageState { None, Loading, Ready, Failed };

  struct TileEntry {
    TileId id;
    Vec3d origin;          // ECEF of the tile centre on the ellipsoid
    double radius = 0;     // bounding sphere around `origin`
    Vec3d samples[9];      // corners, edge midpoints, centre: for the horizon test
    double widthMetres = 0;
    MeshId mesh = 0;
    TextureId texture = 0;
    ImageState image = ImageState::None;
    double retryAt = 0;
    uint64_t lastUsedFrame = 0;
    bool pinned = false;
  };

  TileEntry& entry(const TileId& id);
  void ensureMesh(TileEntry& tile);
  void selectRecursive(const TileId& id, const ViewState& view, const Frustum& frustum, int depthBudget);
  void requestImage(TileEntry& tile, double priority);
  void startLoads(double nowSeconds);
  void evict();
  void buildPolarCaps();

  struct Shared;  // state the async callbacks may outlive `this` to reach

  IRenderer* renderer_;
  IHttpClient* http_;
  JobSystem* jobs_;
  MainQueue* mainQueue_;
  DeviceProfile profile_;
  StoragePaths paths_;
  GlobeConfig config_;

  std::unordered_map<TileId, TileEntry, TileIdHash> tiles_;
  std::vector<TileId> selected_;
  struct Wanted {
    TileId id;
    double priority;
  };
  std::vector<Wanted> wanted_;
  std::shared_ptr<Shared> shared_;
  GlobeStats stats_;
  uint64_t frame_ = 0;
  double eyeLat_ = 0, eyeLon_ = 0;  // where the eye is over the ground, this frame
  TextureId placeholderTexture_ = 0;
  TextureId northCapTexture_ = 0, southCapTexture_ = 0;
  MeshId northCapMesh_ = 0, southCapMesh_ = 0;
  Vec3d northCapOrigin_, southCapOrigin_;
};

/** Build the mesh for one tile: a lat/lon grid with a skirt, relative to `origin`. */
void buildTileMesh(const TileId& id, const Vec3d& origin, std::vector<GlobeVertex>* vertices,
                   std::vector<uint16_t>* indices);

}  // namespace omni
