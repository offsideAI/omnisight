// Geodesy on the WGS84 ellipsoid, plus the Web Mercator tile pyramid the
// imagery uses.
#pragma once

#include <cstdint>
#include <functional>

#include "core/math.h"

namespace omni {

inline constexpr double kWgs84A = 6378137.0;            // equatorial radius, m
inline constexpr double kWgs84F = 1.0 / 298.257223563;  // flattening
inline constexpr double kWgs84B = kWgs84A * (1.0 - kWgs84F);
inline constexpr double kWgs84E2 = kWgs84F * (2.0 - kWgs84F);
/** Mean Earth radius used for great-circle distances (matches the web client's haversine). */
inline constexpr double kEarthMeanRadius = 6371008.8;
/** Latitude where the Web Mercator square ends. */
inline constexpr double kMercatorMaxLat = 85.05112877980659 * kDegToRad;

/** Geodetic position: latitude and longitude in radians, height above the ellipsoid in metres. */
struct LatLon {
  double lat = 0, lon = 0, height = 0;
};

Vec3d geodeticToEcef(double latRad, double lonRad, double heightM = 0.0);
inline Vec3d geodeticToEcef(const LatLon& p) { return geodeticToEcef(p.lat, p.lon, p.height); }
LatLon ecefToGeodetic(const Vec3d& p);

/** Local tangent frame at a point: unit east, north and (ellipsoid-normal) up, in ECEF. */
struct EnuFrame {
  Vec3d east, north, up;
};
EnuFrame enuFrameAt(double latRad, double lonRad);

/** Great-circle distance on the mean sphere, metres. */
double haversineM(double lat1, double lon1, double lat2, double lon2);
/** Initial bearing from point 1 to point 2, radians clockwise from north in [0, 2pi). */
double initialBearing(double lat1, double lon1, double lat2, double lon2);
/** The point reached from (lat, lon) after `distanceM` along `bearingRad` on the mean sphere. */
LatLon destinationPoint(double lat, double lon, double bearingRad, double distanceM);
/** A point a fraction `t` of the way along the great circle from a to b. */
LatLon greatCircleInterpolate(const LatLon& a, const LatLon& b, double t);

/**
 * Whether the ellipsoid hides `point` from `eye` (both ECEF). Points on the
 * near side, and anything above the horizon, are visible.
 */
bool isOccludedByEarth(const Vec3d& eye, const Vec3d& point);

/** First intersection of a ray with the ellipsoid, if any. `dir` need not be normalised. */
bool rayEllipsoid(const Vec3d& origin, const Vec3d& dir, Vec3d* hit);

// ---- Web Mercator tiles ---------------------------------------------------

struct TileId {
  uint8_t z = 0;
  uint32_t x = 0, y = 0;

  bool operator==(const TileId& o) const { return z == o.z && x == o.x && y == o.y; }
  bool operator!=(const TileId& o) const { return !(*this == o); }
  uint64_t key() const { return (static_cast<uint64_t>(z) << 56) | (static_cast<uint64_t>(x) << 28) | y; }
  TileId parent() const { return z == 0 ? *this : TileId{static_cast<uint8_t>(z - 1), x >> 1, y >> 1}; }
  TileId child(int i) const {
    return {static_cast<uint8_t>(z + 1), (x << 1) | static_cast<uint32_t>(i & 1),
            (y << 1) | static_cast<uint32_t>((i >> 1) & 1)};
  }
};

struct TileIdHash {
  size_t operator()(const TileId& t) const { return std::hash<uint64_t>()(t.key()); }
};

/** Geographic bounds of a tile, radians. North is the larger latitude. */
struct TileBounds {
  double west = 0, south = 0, east = 0, north = 0;
};
TileBounds tileBounds(const TileId& id);
/** Mercator Y in [0,1] (0 at the north edge) to latitude, radians. */
double mercatorYToLat(double y01);
double latToMercatorY(double latRad);
/** The tile at zoom `z` that contains a point; latitude is clamped to the Mercator square. */
TileId tileContaining(double latRad, double lonRad, int z);

}  // namespace omni
