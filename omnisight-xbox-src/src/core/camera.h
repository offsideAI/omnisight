// The globe camera: an orbit rig around a point on the ellipsoid.
#pragma once

#include "core/geo.h"
#include "core/math.h"

namespace omni {

/** Where the camera looks and from how far. Angles in radians. */
struct CameraPose {
  double lat = 20.0 * kDegToRad;
  double lon = 0.0;
  double range = 2.0e7;   // metres from the eye to the target point
  double heading = 0.0;   // direction the view faces, clockwise from north
  double tilt = 0.0;      // 0 looks straight down; larger looks toward the horizon
};

inline constexpr double kCameraMinRange = 300.0;
inline constexpr double kCameraMaxRange = 5.0e7;
inline constexpr double kCameraMaxTilt = 80.0 * kDegToRad;

/** Everything a renderer or a hit test needs about one frame's view. */
struct ViewState {
  Vec3d eye;          // ECEF
  Vec3d forward;      // unit
  Mat4 view;          // rotation only; subtract `eye` from world positions first
  Mat4 proj;
  Mat4 viewProj;      // proj * view
  double fovY = 45.0 * kDegToRad;
  double aspect = 16.0 / 9.0;
  double zNear = 1.0, zFar = 1.0e8;
  double eyeAltitude = 0;  // metres above the ellipsoid
  int width = 1920, height = 1080;

  /**
   * Project an ECEF point to pixels (origin top-left). Returns false when the
   * point is behind the eye. `viewDepth` is the distance along the view axis.
   */
  bool project(const Vec3d& world, float* sx, float* sy, double* viewDepth = nullptr) const;
  /** World-space direction of the ray through a pixel. */
  Vec3d rayThroughPixel(float sx, float sy) const;
  /** Metres one pixel spans at a given distance from the eye. */
  double metresPerPixelAt(double distance) const;
};

class GlobeCamera {
 public:
  const CameraPose& pose() const { return pose_; }
  void setPose(const CameraPose& pose);

  /**
   * Apply one frame of stick input. `move` pans along the ground in the view's
   * frame, `look` orbits (x) and tilts (y), `zoom` is +1 in / -1 out.
   */
  void applyInput(Vec2 move, Vec2 look, float zoom, double dt, double sensitivity);

  /** Glide to a pose. With `instant` (reduced motion) the camera cuts there. */
  void flyTo(const CameraPose& target, bool instant);
  bool isFlying() const { return flying_; }
  void cancelFlight() { flying_ = false; }

  /** Advance any flight in progress. */
  void update(double dt);

  /** Keep the target on a moving point (follow mode) without changing range or angles. */
  void trackPoint(double lat, double lon);

  ViewState viewState(int width, int height) const;

  /** Largest tilt allowed at a range: the view flattens out as it pulls back to the whole globe. */
  static double maxTiltForRange(double range);

 private:
  static CameraPose clampPose(CameraPose pose);

  CameraPose pose_;
  bool flying_ = false;
  CameraPose flightFrom_, flightTo_;
  double flightTime_ = 0, flightDuration_ = 0, flightHop_ = 0;
};

}  // namespace omni
