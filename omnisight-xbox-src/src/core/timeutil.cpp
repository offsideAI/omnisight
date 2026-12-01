#include "core/timeutil.h"

#include <cmath>
#include <cstdio>

namespace omni {

namespace {

// Howard Hinnant's days-from-civil algorithms.
int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153u * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2u) / 5u + static_cast<unsigned>(d) - 1u;
  const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

void civilFromDays(int64_t z, int* y, int* m, int* d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
  const int64_t yy = static_cast<int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
  const unsigned mp = (5u * doy + 2u) / 153u;
  *d = static_cast<int>(doy - (153u * mp + 2u) / 5u + 1u);
  *m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  *y = static_cast<int>(yy + (*m <= 2));
}

}  // namespace

CivilTime civilFromUnixMs(int64_t unixMs) {
  int64_t seconds = unixMs / 1000;
  if (unixMs % 1000 < 0) --seconds;
  int64_t days = seconds / 86400;
  int64_t rem = seconds % 86400;
  if (rem < 0) {
    rem += 86400;
    --days;
  }
  CivilTime t;
  civilFromDays(days, &t.year, &t.month, &t.day);
  t.hour = static_cast<int>(rem / 3600);
  t.minute = static_cast<int>((rem % 3600) / 60);
  t.second = static_cast<int>(rem % 60);
  return t;
}

int64_t unixMsFromCivil(int year, int month, int day, int hour, int minute, double second) {
  const int64_t days = daysFromCivil(year, month, day);
  return days * 86400000LL + hour * 3600000LL + minute * 60000LL + static_cast<int64_t>(std::llround(second * 1000.0));
}

std::string formatUtc(int64_t unixMs) {
  const CivilTime t = civilFromUnixMs(unixMs);
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d:%02dZ", t.year, t.month, t.day, t.hour, t.minute,
                t.second);
  return buffer;
}

std::string formatUtcTime(int64_t unixMs) {
  const CivilTime t = civilFromUnixMs(unixMs);
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02dZ", t.hour, t.minute, t.second);
  return buffer;
}

std::string formatAge(int64_t nowMs, int64_t thenMs) {
  const int64_t seconds = (nowMs - thenMs) / 1000;
  char buffer[32];
  if (seconds < 60) return "just now";
  if (seconds < 3600) {
    std::snprintf(buffer, sizeof(buffer), "%d min ago", static_cast<int>(seconds / 60));
  } else if (seconds < 86400) {
    std::snprintf(buffer, sizeof(buffer), "%d h ago", static_cast<int>(seconds / 3600));
  } else {
    std::snprintf(buffer, sizeof(buffer), "%d d ago", static_cast<int>(seconds / 86400));
  }
  return buffer;
}

}  // namespace omni
