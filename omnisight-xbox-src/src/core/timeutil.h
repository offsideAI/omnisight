// Calendar and clock helpers. The app clock is always UTC milliseconds since
// 1970, supplied by the host each frame, so tests can run at any fixed time.
#pragma once

#include <cstdint>
#include <string>

namespace omni {

inline constexpr double kUnixEpochJd = 2440587.5;

inline double unixMsToJulian(int64_t unixMs) {
  return kUnixEpochJd + static_cast<double>(unixMs) / 86400000.0;
}

struct CivilTime {
  int year = 1970, month = 1, day = 1, hour = 0, minute = 0, second = 0;
};

/** UTC calendar fields for a Unix time in milliseconds (proleptic Gregorian). */
CivilTime civilFromUnixMs(int64_t unixMs);
/** Unix milliseconds for a UTC calendar date. */
int64_t unixMsFromCivil(int year, int month, int day, int hour = 0, int minute = 0, double second = 0.0);

/** "2026-12-01 14:03:22Z" */
std::string formatUtc(int64_t unixMs);
/** "14:03:22Z" */
std::string formatUtcTime(int64_t unixMs);
/** "3 min ago", "2 h ago", "just now" — for event ages. */
std::string formatAge(int64_t nowMs, int64_t thenMs);

}  // namespace omni
