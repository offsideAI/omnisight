// Small linear-algebra kit shared by every part of the client.
//
// Conventions (the renderers and shaders rely on these):
//   * World space is Earth-centred Earth-fixed (ECEF), metres, right-handed:
//     +X through (lat 0, lon 0), +Y through (lat 0, lon 90E), +Z through the
//     north pole.
//   * Matrices are row-major (m[row][col]) and multiply column vectors:
//     clip = projection * view * position.
//   * Clip space is Direct3D's: x,y in [-1,1] with +y up, z in [0,1] with the
//     near plane at 0.
//   * World positions are doubles. Anything handed to a renderer is first made
//     relative to the eye and only then narrowed to float, so there is no
//     jitter close to the ground.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace omni {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 2.0 * kPi;
inline constexpr double kDegToRad = kPi / 180.0;
inline constexpr double kRadToDeg = 180.0 / kPi;

template <typename T>
constexpr T clampValue(T v, T lo, T hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

template <typename T>
constexpr T lerp(T a, T b, T t) {
  return a + (b - a) * t;
}

/** Wrap an angle to (-pi, pi]. */
inline double wrapPi(double a) {
  a = std::fmod(a + kPi, kTwoPi);
  if (a <= 0.0) a += kTwoPi;
  return a - kPi;
}

/** Wrap an angle to [0, 2pi). */
inline double wrapTwoPi(double a) {
  a = std::fmod(a, kTwoPi);
  return a < 0.0 ? a + kTwoPi : a;
}

inline double smoothstep(double t) {
  t = clampValue(t, 0.0, 1.0);
  return t * t * (3.0 - 2.0 * t);
}

struct Vec2 {
  float x = 0, y = 0;
};

template <typename T>
struct Vec3T {
  T x = 0, y = 0, z = 0;

  constexpr Vec3T() = default;
  constexpr Vec3T(T x_, T y_, T z_) : x(x_), y(y_), z(z_) {}
  template <typename U>
  constexpr explicit Vec3T(const Vec3T<U>& o)
      : x(static_cast<T>(o.x)), y(static_cast<T>(o.y)), z(static_cast<T>(o.z)) {}

  constexpr Vec3T operator+(const Vec3T& o) const { return {x + o.x, y + o.y, z + o.z}; }
  constexpr Vec3T operator-(const Vec3T& o) const { return {x - o.x, y - o.y, z - o.z}; }
  constexpr Vec3T operator*(T s) const { return {x * s, y * s, z * s}; }
  constexpr Vec3T operator/(T s) const { return {x / s, y / s, z / s}; }
  constexpr Vec3T operator-() const { return {-x, -y, -z}; }
  Vec3T& operator+=(const Vec3T& o) { x += o.x; y += o.y; z += o.z; return *this; }
};

using Vec3d = Vec3T<double>;
using Vec3f = Vec3T<float>;

template <typename T>
constexpr T dot(const Vec3T<T>& a, const Vec3T<T>& b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

template <typename T>
constexpr Vec3T<T> cross(const Vec3T<T>& a, const Vec3T<T>& b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

template <typename T>
T length(const Vec3T<T>& a) {
  return std::sqrt(dot(a, a));
}

template <typename T>
Vec3T<T> normalize(const Vec3T<T>& a) {
  const T len = length(a);
  return len > T(0) ? a / len : Vec3T<T>{};
}

struct Vec4d {
  double x = 0, y = 0, z = 0, w = 0;
};

/** Row-major 4x4 of doubles; narrowed to float only at the renderer boundary. */
struct Mat4 {
  double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};

  static Mat4 identity() { return {}; }

  Mat4 operator*(const Mat4& o) const {
    Mat4 r;
    for (int i = 0; i < 4; ++i) {
      for (int j = 0; j < 4; ++j) {
        double s = 0;
        for (int k = 0; k < 4; ++k) s += m[i][k] * o.m[k][j];
        r.m[i][j] = s;
      }
    }
    return r;
  }

  Vec4d transform(const Vec3d& p, double w = 1.0) const {
    return {
        m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z + m[0][3] * w,
        m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z + m[1][3] * w,
        m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z + m[2][3] * w,
        m[3][0] * p.x + m[3][1] * p.y + m[3][2] * p.z + m[3][3] * w,
    };
  }

  /** Narrow to 16 floats, still row-major. */
  void toFloats(float out[16]) const {
    for (int i = 0; i < 4; ++i)
      for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<float>(m[i][j]);
  }
};

/**
 * A view matrix for an eye sitting at the origin (rotation only): callers
 * subtract the eye from world positions themselves, in double precision.
 */
inline Mat4 viewRotation(const Vec3d& forward, const Vec3d& upHint) {
  const Vec3d f = normalize(forward);
  const Vec3d r = normalize(cross(f, upHint));
  const Vec3d u = cross(r, f);
  Mat4 v;
  v.m[0][0] = r.x;  v.m[0][1] = r.y;  v.m[0][2] = r.z;  v.m[0][3] = 0;
  v.m[1][0] = u.x;  v.m[1][1] = u.y;  v.m[1][2] = u.z;  v.m[1][3] = 0;
  // View space looks down +Z so clip w is simply view z.
  v.m[2][0] = f.x;  v.m[2][1] = f.y;  v.m[2][2] = f.z;  v.m[2][3] = 0;
  v.m[3][0] = 0;    v.m[3][1] = 0;    v.m[3][2] = 0;    v.m[3][3] = 1;
  return v;
}

/** Perspective projection: view +Z forward, depth 0 at near and 1 at far. */
inline Mat4 perspective(double fovYRad, double aspect, double zNear, double zFar) {
  const double f = 1.0 / std::tan(fovYRad * 0.5);
  Mat4 p;
  p.m[0][0] = f / aspect;
  p.m[1][1] = f;
  p.m[2][2] = zFar / (zFar - zNear);
  p.m[2][3] = -zNear * zFar / (zFar - zNear);
  p.m[3][2] = 1.0;
  p.m[3][3] = 0.0;
  return p;
}

/** 8-bit sRGB colour with straight alpha, packed as 0xAABBGGRR (little-endian RGBA bytes). */
struct Color {
  uint8_t r = 255, g = 255, b = 255, a = 255;

  constexpr Color() = default;
  constexpr Color(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255) : r(r_), g(g_), b(b_), a(a_) {}

  /** From 0xRRGGBB, the way colours are written in design specs. */
  static constexpr Color hex(uint32_t rgb, uint8_t alpha = 255) {
    return {static_cast<uint8_t>((rgb >> 16) & 0xFF), static_cast<uint8_t>((rgb >> 8) & 0xFF),
            static_cast<uint8_t>(rgb & 0xFF), alpha};
  }

  constexpr Color withAlpha(uint8_t alpha) const { return {r, g, b, alpha}; }
  constexpr uint32_t packed() const {
    return static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8) | (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
  }
  constexpr bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
};

}  // namespace omni
