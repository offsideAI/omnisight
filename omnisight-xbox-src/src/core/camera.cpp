#include "core/camera.h"

namespace omni {

namespace {
constexpr double kMaxLat = 89.5 * kDegToRad;
constexpr double kPanRangesPerSecond = 0.85;  // ground speed as a fraction of range, full stick
constexpr double kOrbitRadPerSecond = 1.5;
constexpr double kTiltRadPerSecond = 0.9;
constexpr double kZoomRatePerSecond = 1.7;    // e-foldings per second, full trigger
}  // namespace

bool ViewState::project(const Vec3d& world, float* sx, float* sy, double* viewDepth) const {
  const Vec4d clip = viewProj.transform(world - eye);
  if (viewDepth) *viewDepth = clip.w;
  if (clip.w <= 1e-6) return false;
  const double ndcX = clip.x / clip.w, ndcY = clip.y / clip.w;
  *sx = static_cast<float>((ndcX * 0.5 + 0.5) * width);
  *sy = static_cast<float>((0.5 - ndcY * 0.5) * height);
  return true;
}

Vec3d ViewState::rayThroughPixel(float sx, float sy) const {
  const double ndcX = (sx / width) * 2.0 - 1.0;
  const double ndcY = 1.0 - (sy / height) * 2.0;
  const double tanHalf = std::tan(fovY * 0.5);
  // View space: +x right, +y up, +z forward. The view matrix rows are those axes in world space.
  const Vec3d right{view.m[0][0], view.m[0][1], view.m[0][2]};
  const Vec3d up{view.m[1][0], view.m[1][1], view.m[1][2]};
  const Vec3d fwd{view.m[2][0], view.m[2][1], view.m[2][2]};
  return normalize(fwd + right * (ndcX * tanHalf * aspect) + up * (ndcY * tanHalf));
}

double ViewState::metresPerPixelAt(double distance) const {
  return 2.0 * distance * std::tan(fovY * 0.5) / height;
}

double GlobeCamera::maxTiltForRange(double range) {
  // Full tilt up to 1,500 km; none beyond 12,000 km, where a tilted rig would
  // swing the globe out of frame.
  const double t = (std::log(range) - std::log(1.5e6)) / (std::log(1.2e7) - std::log(1.5e6));
  return kCameraMaxTilt * (1.0 - smoothstep(t));
}

CameraPose GlobeCamera::clampPose(CameraPose pose) {
  pose.lat = clampValue(pose.lat, -kMaxLat, kMaxLat);
  pose.lon = wrapPi(pose.lon);
  pose.range = clampValue(pose.range, kCameraMinRange, kCameraMaxRange);
  pose.heading = wrapTwoPi(pose.heading);
  pose.tilt = clampValue(pose.tilt, 0.0, maxTiltForRange(pose.range));
  return pose;
}

void GlobeCamera::setPose(const CameraPose& pose) {
  pose_ = clampPose(pose);
  flying_ = false;
}

void GlobeCamera::applyInput(Vec2 move, Vec2 look, float zoom, double dt, double sensitivity) {
  const bool any = move.x != 0.0f || move.y != 0.0f || look.x != 0.0f || look.y != 0.0f || zoom != 0.0f;
  if (!any) return;
  flying_ = false;  // the player always wins over an automated flight

  const double moveLength = std::sqrt(static_cast<double>(move.x) * move.x + static_cast<double>(move.y) * move.y);
  if (moveLength > 0.0) {
    const double distance = pose_.range * kPanRangesPerSecond * sensitivity * moveLength * dt;
    const double bearing = pose_.heading + std::atan2(static_cast<double>(move.x), static_cast<double>(move.y));
    const LatLon next = destinationPoint(pose_.lat, pose_.lon, bearing, distance);
    if (std::fabs(next.lat) < kMaxLat) {
      // Meridians converge: carry the heading along the great circle so that
      // "up" on the stick keeps moving the same way on screen.
      const double arrival = initialBearing(next.lat, next.lon, pose_.lat, pose_.lon) + kPi;
      pose_.heading += wrapPi(arrival - bearing);
      pose_.lat = next.lat;
      pose_.lon = next.lon;
    }
  }

  pose_.heading += look.x * kOrbitRadPerSecond * sensitivity * dt;
  pose_.tilt += look.y * kTiltRadPerSecond * sensitivity * dt;
  pose_.range *= std::exp(-static_cast<double>(zoom) * kZoomRatePerSecond * sensitivity * dt);
  pose_ = clampPose(pose_);
}

void GlobeCamera::flyTo(const CameraPose& target, bool instant) {
  const CameraPose to = clampPose(target);
  if (instant) {
    pose_ = to;
    flying_ = false;
    return;
  }
  flightFrom_ = pose_;
  flightTo_ = to;
  const double distance = haversineM(pose_.lat, pose_.lon, to.lat, to.lon);
  flightDuration_ = clampValue(1.1 + distance / 4.0e6, 1.1, 3.6);
  // Long hops rise so the ground does not smear past: peak range grows with distance.
  const double cruise = std::min(kCameraMaxRange * 0.5, distance * 1.3);
  flightHop_ = std::max(0.0, cruise - std::max(pose_.range, to.range));
  flightTime_ = 0;
  flying_ = true;
}

void GlobeCamera::update(double dt) {
  if (!flying_) return;
  flightTime_ += dt;
  const double raw = clampValue(flightTime_ / flightDuration_, 0.0, 1.0);
  const double t = smoothstep(raw);
  const LatLon position = greatCircleInterpolate({flightFrom_.lat, flightFrom_.lon, 0}, {flightTo_.lat, flightTo_.lon, 0}, t);
  CameraPose pose;
  pose.lat = position.lat;
  pose.lon = position.lon;
  pose.range = std::exp(lerp(std::log(flightFrom_.range), std::log(flightTo_.range), t)) +
               flightHop_ * std::sin(kPi * t);
  pose.heading = flightFrom_.heading + wrapPi(flightTo_.heading - flightFrom_.heading) * t;
  pose.tilt = lerp(flightFrom_.tilt, flightTo_.tilt, t);
  pose_ = clampPose(pose);
  if (raw >= 1.0) {
    pose_ = flightTo_;
    flying_ = false;
  }
}

void GlobeCamera::trackPoint(double lat, double lon) {
  pose_.lat = clampValue(lat, -kMaxLat, kMaxLat);
  pose_.lon = wrapPi(lon);
}

ViewState GlobeCamera::viewState(int width, int height) const {
  ViewState v;
  v.width = width;
  v.height = height;
  v.aspect = static_cast<double>(width) / std::max(1, height);

  const Vec3d target = geodeticToEcef(pose_.lat, pose_.lon, 0.0);
  const EnuFrame frame = enuFrameAt(pose_.lat, pose_.lon);
  const Vec3d ahead = frame.north * std::cos(pose_.heading) + frame.east * std::sin(pose_.heading);
  const double ct = std::cos(pose_.tilt), st = std::sin(pose_.tilt);
  v.eye = target + (frame.up * ct - ahead * st) * pose_.range;
  v.forward = normalize(target - v.eye);
  // The rig's own up vector: `ahead` when looking straight down, tipping toward
  // the local vertical as the view tilts to the horizon.
  const Vec3d up = ahead * ct + frame.up * st;
  v.view = viewRotation(v.forward, up);

  v.eyeAltitude = ecefToGeodetic(v.eye).height;
  v.zNear = clampValue(v.eyeAltitude * 0.05, 0.5, 2.0e5);
  // Far enough for satellites on the far side out to geostationary distance.
  v.zFar = length(v.eye) + 6.0e7;
  v.proj = perspective(v.fovY, v.aspect, v.zNear, v.zFar);
  v.viewProj = v.proj * v.view;
  return v;
}

}  // namespace omni
