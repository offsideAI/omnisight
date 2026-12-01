// String helpers shared by layers and UI.
#pragma once

#include <cstdint>
#include <string>

namespace omni {

/** printf into a std::string (results longer than 511 bytes are truncated). */
#if defined(__GNUC__) || defined(__clang__)
std::string strFormat(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#else
std::string strFormat(const char* fmt, ...);
#endif

std::string trimCopy(const std::string& s);
std::string upperCopy(std::string s);
/** 12345678 -> "12,345,678" */
std::string withThousands(int64_t value);
/** "48.8566°N  2.3522°E" from radians. */
std::string formatLatLon(double latRad, double lonRad);
/** "1,240 km", "850 m": a distance for people, not instruments. */
std::string formatDistance(double metres);

}  // namespace omni
