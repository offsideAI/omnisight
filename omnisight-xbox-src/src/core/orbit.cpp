#include "core/orbit.h"

#include <cstdlib>
#include <cstring>

#include "core/timeutil.h"
#include "omni_sgp4_shim.h"

namespace omni {

namespace {

constexpr double kEarthRotationRadPerSec = 7.29211514670698e-5;

std::string_view trimRight(std::string_view s) {
  while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n' || s.back() == '\t')) s.remove_suffix(1);
  return s;
}

std::string_view trim(std::string_view s) {
  s = trimRight(s);
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  return s;
}

/** Columns [from, to) of a TLE line as a number; blank fields read as zero. */
double field(std::string_view line, size_t from, size_t to) {
  char buffer[32];
  const size_t len = std::min(to - from, sizeof(buffer) - 1);
  std::memcpy(buffer, line.data() + from, len);
  buffer[len] = 0;
  return std::strtod(buffer, nullptr);
}

/** A TLE "assumed decimal point" exponent field such as " 28098-4" => 0.28098e-4. */
double exponentField(std::string_view line, size_t from, size_t to) {
  // Layout: sign, mantissa digits, exponent sign, exponent digit.
  const std::string_view raw = line.substr(from, to - from);
  const double sign = raw[0] == '-' ? -1.0 : 1.0;
  char mantissa[16] = "0.";
  size_t n = 2;
  for (size_t i = 1; i + 2 < raw.size() && n + 1 < sizeof(mantissa); ++i) {
    if (raw[i] >= '0' && raw[i] <= '9') mantissa[n++] = raw[i];
  }
  mantissa[n] = 0;
  const char expSign = raw[raw.size() - 2];
  const char expDigit = raw[raw.size() - 1];
  int exponent = expDigit >= '0' && expDigit <= '9' ? expDigit - '0' : 0;
  if (expSign == '-') exponent = -exponent;
  return sign * std::strtod(mantissa, nullptr) * std::pow(10.0, exponent);
}

bool checksumOk(std::string_view line) {
  if (line.size() < 69) return false;
  int sum = 0;
  for (size_t i = 0; i < 68; ++i) {
    const char c = line[i];
    if (c >= '0' && c <= '9') sum += c - '0';
    else if (c == '-') sum += 1;
  }
  return line[68] == static_cast<char>('0' + sum % 10);
}

}  // namespace

bool parseTle(std::string_view name, std::string_view line1, std::string_view line2, Satellite* out) {
  line1 = trimRight(line1);
  line2 = trimRight(line2);
  if (line1.size() < 69 || line2.size() < 69) return false;
  if (line1[0] != '1' || line2[0] != '2') return false;
  if (!checksumOk(line1) || !checksumOk(line2)) return false;
  if (line1.substr(2, 5) != line2.substr(2, 5)) return false;

  Satellite sat;
  sat.name = std::string(trim(name));
  // Catalogue numbers above 99999 use "Alpha-5" (a leading letter); keep the
  // digits we can and let the name identify the object.
  sat.noradId = static_cast<int>(field(line1, 2, 7));
  sat.intlDesignator = std::string(trim(line1.substr(9, 8)));
  if (sat.name.empty()) sat.name = "NORAD " + std::string(trim(line1.substr(2, 5)));
  // CelesTrak prefixes names with "0 " in 3LE format.
  if (sat.name.size() > 2 && sat.name[0] == '0' && sat.name[1] == ' ') sat.name.erase(0, 2);

  int year = static_cast<int>(field(line1, 18, 20));
  year += year < 57 ? 2000 : 1900;
  const double dayOfYear = field(line1, 20, 32);
  if (dayOfYear < 1.0 || dayOfYear >= 367.0) return false;
  // Julian date of 1 January 00:00 UTC of that year, then add the day count.
  const double jdJan1 = unixMsToJulian(unixMsFromCivil(year, 1, 1));
  const double wholeDays = std::floor(dayOfYear - 1.0);
  const double epochJdWhole = jdJan1 + wholeDays;
  const double epochJdFrac = (dayOfYear - 1.0) - wholeDays;
  sat.epochJd = epochJdWhole + epochJdFrac;

  const double bstar = exponentField(line1, 53, 61);
  sat.inclinationDeg = field(line2, 8, 16);
  const double raanDeg = field(line2, 17, 25);
  char ecc[16] = "0.";
  std::memcpy(ecc + 2, line2.data() + 26, 7);
  ecc[9] = 0;
  sat.eccentricity = std::strtod(ecc, nullptr);
  const double argpDeg = field(line2, 34, 42);
  const double meanAnomalyDeg = field(line2, 43, 51);
  sat.meanMotionRevPerDay = field(line2, 52, 63);
  if (sat.meanMotionRevPerDay <= 0.0 || sat.eccentricity >= 1.0) return false;

  sat.record.assign((omni_sgp4_record_size() + sizeof(double) - 1) / sizeof(double), 0.0);
  const double noKozai = sat.meanMotionRevPerDay * kTwoPi / 1440.0;
  const int error =
      omni_sgp4_init(sat.record.data(), epochJdWhole, epochJdFrac, bstar, sat.inclinationDeg * kDegToRad,
                     raanDeg * kDegToRad, sat.eccentricity, argpDeg * kDegToRad, meanAnomalyDeg * kDegToRad, noKozai);
  if (error != 0) return false;
  *out = std::move(sat);
  return true;
}

std::vector<Satellite> parseTleFile(std::string_view text) {
  std::vector<std::string_view> lines;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string_view::npos) end = text.size();
    const std::string_view line = trimRight(text.substr(start, end - start));
    if (!line.empty()) lines.push_back(line);
    start = end + 1;
  }
  std::vector<Satellite> sats;
  for (size_t i = 0; i < lines.size();) {
    const bool isLine1 = lines[i].size() >= 69 && lines[i][0] == '1' && lines[i][1] == ' ';
    if (isLine1 && i + 1 < lines.size()) {
      Satellite sat;
      if (parseTle("", lines[i], lines[i + 1], &sat)) sats.push_back(std::move(sat));
      i += 2;
    } else if (i + 2 < lines.size() && lines[i + 1].size() >= 69 && lines[i + 1][0] == '1') {
      Satellite sat;
      if (parseTle(lines[i], lines[i + 1], lines[i + 2], &sat)) sats.push_back(std::move(sat));
      i += 3;
    } else {
      ++i;
    }
  }
  return sats;
}

bool propagateTeme(Satellite& sat, double minutesSinceEpoch, double rKm[3], double vKmS[3]) {
  if (!sat.valid()) return false;
  return omni_sgp4_propagate(sat.record.data(), minutesSinceEpoch, rKm, vKmS) == 0;
}

double greenwichSiderealTime(int64_t unixMs) {
  return omni_sgp4_gstime(unixMsToJulian(unixMs));
}

namespace {

/** Rotate a TEME vector about Z by -gmst into the Earth-fixed frame (no polar motion). */
Vec3d temeToEcef(const double v[3], double gmst) {
  const double c = std::cos(gmst), s = std::sin(gmst);
  return {v[0] * c + v[1] * s, -v[0] * s + v[1] * c, v[2]};
}

}  // namespace

SatelliteState propagate(Satellite& sat, int64_t unixMs) {
  SatelliteState state;
  const double minutes = (unixMsToJulian(unixMs) - sat.epochJd) * 1440.0;
  double r[3], v[3];
  if (!propagateTeme(sat, minutes, r, v)) return state;
  const double gmst = greenwichSiderealTime(unixMs);
  state.positionEcef = temeToEcef(r, gmst) * 1000.0;
  const Vec3d inertialVelocity = temeToEcef(v, gmst) * 1000.0;
  // Remove the frame's own rotation: v_fixed = v_inertial - omega x r.
  const Vec3d omega{0.0, 0.0, kEarthRotationRadPerSec};
  state.velocityEcef = inertialVelocity - cross(omega, state.positionEcef);
  state.ok = std::isfinite(state.positionEcef.x) && std::isfinite(state.positionEcef.y) &&
             std::isfinite(state.positionEcef.z);
  return state;
}

std::vector<Vec3d> orbitRing(Satellite& sat, int64_t unixMs, int samples) {
  std::vector<Vec3d> ring;
  const double period = sat.periodMinutes();
  if (!sat.valid() || period <= 0.0 || samples < 3) return ring;
  const double now = (unixMsToJulian(unixMs) - sat.epochJd) * 1440.0;
  const double gmst = greenwichSiderealTime(unixMs);
  ring.reserve(static_cast<size_t>(samples) + 1);
  for (int i = 0; i <= samples; ++i) {
    double r[3], v[3];
    if (!propagateTeme(sat, now + period * i / samples, r, v)) continue;
    ring.push_back(temeToEcef(r, gmst) * 1000.0);
  }
  return ring;
}

}  // namespace omni
