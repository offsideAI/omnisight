#include "core/geo.h"

namespace omni {

Vec3d geodeticToEcef(double lat, double lon, double h) {
  const double sinLat = std::sin(lat), cosLat = std::cos(lat);
  const double n = kWgs84A / std::sqrt(1.0 - kWgs84E2 * sinLat * sinLat);
  return {(n + h) * cosLat * std::cos(lon), (n + h) * cosLat * std::sin(lon), (n * (1.0 - kWgs84E2) + h) * sinLat};
}

LatLon ecefToGeodetic(const Vec3d& p) {
  // Bowring's closed form, then two Newton refinements: sub-millimetre from
  // the surface out to geostationary altitude.
  const double lon = std::atan2(p.y, p.x);
  const double rho = std::sqrt(p.x * p.x + p.y * p.y);
  if (rho < 1e-9) {
    const double lat = p.z >= 0 ? kPi / 2 : -kPi / 2;
    return {lat, 0.0, std::fabs(p.z) - kWgs84B};
  }
  const double ep2 = (kWgs84A * kWgs84A - kWgs84B * kWgs84B) / (kWgs84B * kWgs84B);
  const double theta = std::atan2(p.z * kWgs84A, rho * kWgs84B);
  const double st = std::sin(theta), ct = std::cos(theta);
  double lat = std::atan2(p.z + ep2 * kWgs84B * st * st * st, rho - kWgs84E2 * kWgs84A * ct * ct * ct);
  double h = 0;
  for (int i = 0; i < 2; ++i) {
    const double sinLat = std::sin(lat);
    const double n = kWgs84A / std::sqrt(1.0 - kWgs84E2 * sinLat * sinLat);
    h = rho / std::cos(lat) - n;
    lat = std::atan2(p.z, rho * (1.0 - kWgs84E2 * n / (n + h)));
  }
  const double sinLat = std::sin(lat);
  const double n = kWgs84A / std::sqrt(1.0 - kWgs84E2 * sinLat * sinLat);
  // Near the poles rho/cos(lat) loses precision; use the z form there.
  h = std::fabs(std::cos(lat)) > 1e-3 ? rho / std::cos(lat) - n : p.z / sinLat - n * (1.0 - kWgs84E2);
  return {lat, lon, h};
}

EnuFrame enuFrameAt(double lat, double lon) {
  const double sLat = std::sin(lat), cLat = std::cos(lat);
  const double sLon = std::sin(lon), cLon = std::cos(lon);
  EnuFrame f;
  f.east = {-sLon, cLon, 0.0};
  f.north = {-sLat * cLon, -sLat * sLon, cLat};
  f.up = {cLat * cLon, cLat * sLon, sLat};
  return f;
}

double haversineM(double lat1, double lon1, double lat2, double lon2) {
  const double dLat = lat2 - lat1, dLon = lon2 - lon1;
  const double s1 = std::sin(dLat / 2), s2 = std::sin(dLon / 2);
  const double a = s1 * s1 + std::cos(lat1) * std::cos(lat2) * s2 * s2;
  return 2.0 * kEarthMeanRadius * std::asin(std::min(1.0, std::sqrt(a)));
}

double initialBearing(double lat1, double lon1, double lat2, double lon2) {
  const double dLon = lon2 - lon1;
  const double y = std::sin(dLon) * std::cos(lat2);
  const double x = std::cos(lat1) * std::sin(lat2) - std::sin(lat1) * std::cos(lat2) * std::cos(dLon);
  return wrapTwoPi(std::atan2(y, x));
}

LatLon destinationPoint(double lat, double lon, double bearing, double distanceM) {
  const double d = distanceM / kEarthMeanRadius;
  const double sinLat2 = std::sin(lat) * std::cos(d) + std::cos(lat) * std::sin(d) * std::cos(bearing);
  const double lat2 = std::asin(clampValue(sinLat2, -1.0, 1.0));
  const double lon2 =
      lon + std::atan2(std::sin(bearing) * std::sin(d) * std::cos(lat), std::cos(d) - std::sin(lat) * sinLat2);
  return {lat2, wrapPi(lon2), 0.0};
}

LatLon greatCircleInterpolate(const LatLon& a, const LatLon& b, double t) {
  const Vec3d va{std::cos(a.lat) * std::cos(a.lon), std::cos(a.lat) * std::sin(a.lon), std::sin(a.lat)};
  const Vec3d vb{std::cos(b.lat) * std::cos(b.lon), std::cos(b.lat) * std::sin(b.lon), std::sin(b.lat)};
  const double omega = std::acos(clampValue(dot(va, vb), -1.0, 1.0));
  Vec3d v;
  if (omega < 1e-9) {
    v = va;
  } else if (kPi - omega < 1e-6) {
    // Antipodal: every great circle works; go over the pole side deterministically.
    const double lat = lerp(a.lat, b.lat, t);
    return {lat, wrapPi(a.lon + wrapPi(b.lon - a.lon) * t), lerp(a.height, b.height, t)};
  } else {
    const double s = std::sin(omega);
    v = va * (std::sin((1.0 - t) * omega) / s) + vb * (std::sin(t * omega) / s);
  }
  return {std::atan2(v.z, std::sqrt(v.x * v.x + v.y * v.y)), std::atan2(v.y, v.x), lerp(a.height, b.height, t)};
}

bool isOccludedByEarth(const Vec3d& eye, const Vec3d& point) {
  // Work in the space where the ellipsoid is the unit sphere.
  const Vec3d e{eye.x / kWgs84A, eye.y / kWgs84A, eye.z / kWgs84B};
  const Vec3d p{point.x / kWgs84A, point.y / kWgs84A, point.z / kWgs84B};
  const double vh = dot(e, e) - 1.0;
  if (vh <= 0.0) return false;  // eye inside the ellipsoid: nothing sensible to cull
  const Vec3d vt = p - e;
  const double vtDotVc = -dot(vt, e);
  // Behind the horizon plane and inside the horizon cone.
  return vtDotVc > vh && (vtDotVc * vtDotVc) / dot(vt, vt) > vh;
}

bool rayEllipsoid(const Vec3d& origin, const Vec3d& dir, Vec3d* hit) {
  const Vec3d o{origin.x / kWgs84A, origin.y / kWgs84A, origin.z / kWgs84B};
  const Vec3d d{dir.x / kWgs84A, dir.y / kWgs84A, dir.z / kWgs84B};
  const double a = dot(d, d);
  const double b = 2.0 * dot(o, d);
  const double c = dot(o, o) - 1.0;
  const double disc = b * b - 4.0 * a * c;
  if (disc < 0.0 || a == 0.0) return false;
  const double sq = std::sqrt(disc);
  double t = (-b - sq) / (2.0 * a);
  if (t < 0.0) t = (-b + sq) / (2.0 * a);
  if (t < 0.0) return false;
  if (hit) *hit = origin + dir * t;
  return true;
}

double mercatorYToLat(double y01) {
  return std::atan(std::sinh(kPi * (1.0 - 2.0 * y01)));
}

double latToMercatorY(double lat) {
  lat = clampValue(lat, -kMercatorMaxLat, kMercatorMaxLat);
  return 0.5 - std::log(std::tan(kPi / 4 + lat / 2)) / kTwoPi;
}

TileBounds tileBounds(const TileId& id) {
  const double n = static_cast<double>(1u << id.z);
  TileBounds b;
  b.west = (id.x / n) * kTwoPi - kPi;
  b.east = ((id.x + 1) / n) * kTwoPi - kPi;
  b.north = mercatorYToLat(id.y / n);
  b.south = mercatorYToLat((id.y + 1) / n);
  return b;
}

TileId tileContaining(double lat, double lon, int z) {
  const double n = static_cast<double>(1u << z);
  const double x01 = (wrapPi(lon) + kPi) / kTwoPi;
  const double y01 = latToMercatorY(lat);
  const auto clampIndex = [n](double v) {
    return static_cast<uint32_t>(clampValue(std::floor(v * n), 0.0, n - 1.0));
  };
  return {static_cast<uint8_t>(z), clampIndex(x01), clampIndex(y01)};
}

}  // namespace omni
