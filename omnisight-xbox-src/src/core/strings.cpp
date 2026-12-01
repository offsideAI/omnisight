#include "core/strings.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>

#include "core/math.h"

namespace omni {

std::string strFormat(const char* fmt, ...) {
  char buffer[512];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buffer, sizeof(buffer), fmt, args);
  va_end(args);
  return buffer;
}

std::string trimCopy(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
  return s.substr(a, b - a);
}

std::string upperCopy(std::string s) {
  for (char& c : s) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  }
  return s;
}

std::string withThousands(int64_t value) {
  std::string digits = std::to_string(value < 0 ? -value : value);
  for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) digits.insert(static_cast<size_t>(i), ",");
  return value < 0 ? "-" + digits : digits;
}

std::string formatLatLon(double latRad, double lonRad) {
  const double lat = latRad * kRadToDeg, lon = lonRad * kRadToDeg;
  return strFormat("%.4f\xC2\xB0%c  %.4f\xC2\xB0%c", std::fabs(lat), lat >= 0 ? 'N' : 'S', std::fabs(lon),
                   lon >= 0 ? 'E' : 'W');
}

std::string formatDistance(double metres) {
  if (metres < 1000.0) return strFormat("%.0f m", metres);
  if (metres < 100000.0) return strFormat("%.1f km", metres / 1000.0);
  return withThousands(static_cast<int64_t>(std::llround(metres / 1000.0))) + " km";
}

}  // namespace omni
