// Two-line element sets and SGP4 propagation to Earth-fixed coordinates.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/math.h"

namespace omni {

struct Satellite {
  std::string name;
  int noradId = 0;
  std::string intlDesignator;
  double epochJd = 0;         // whole + fractional Julian date of the element set
  double inclinationDeg = 0;
  double eccentricity = 0;
  double meanMotionRevPerDay = 0;
  /** Opaque SGP4 state (ElsetRec), 8-byte aligned. Empty when initialisation failed. */
  std::vector<double> record;

  double periodMinutes() const { return meanMotionRevPerDay > 0 ? 1440.0 / meanMotionRevPerDay : 0.0; }
  bool valid() const { return !record.empty(); }
};

/**
 * Parse a TLE file: optional name line followed by line 1 and line 2, repeated.
 * Malformed or checksum-failing sets are skipped. Element sets SGP4 rejects are
 * dropped too.
 */
std::vector<Satellite> parseTleFile(std::string_view text);

/** Parse one element set. Returns false when the lines are not a valid TLE. */
bool parseTle(std::string_view name, std::string_view line1, std::string_view line2, Satellite* out);

struct SatelliteState {
  Vec3d positionEcef;  // metres
  Vec3d velocityEcef;  // metres per second, in the rotating Earth-fixed frame
  bool ok = false;
};

/** Where a satellite is at a UTC time. `ok` is false when SGP4 reports decay or an error. */
SatelliteState propagate(Satellite& sat, int64_t unixMs);

/** TEME position (km) for cross-checks against other SGP4 implementations. */
bool propagateTeme(Satellite& sat, double minutesSinceEpoch, double rKm[3], double vKmS[3]);

/** Greenwich mean sidereal time, radians. */
double greenwichSiderealTime(int64_t unixMs);

/**
 * One revolution of the orbit as it stands in space right now, expressed in the
 * Earth-fixed frame at `unixMs` (an inertial ring, not a ground track).
 */
std::vector<Vec3d> orbitRing(Satellite& sat, int64_t unixMs, int samples);

}  // namespace omni
