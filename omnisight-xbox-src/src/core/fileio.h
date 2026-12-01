// Whole-file reads and writes. Paths are UTF-8 with forward slashes; the
// standard library maps them on every host we target.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace omni {

bool readFile(const std::string& path, std::string* out);
bool readFileBytes(const std::string& path, std::vector<uint8_t>* out);
/** Write atomically enough for a cache: to a temporary name, then rename. Creates parent directories. */
bool writeFile(const std::string& path, const std::string& bytes);
/** Seconds since the file was last written, or a negative value when it does not exist. */
double fileAgeSeconds(const std::string& path);

/**
 * Keep a cache directory under a size budget: when the files beneath `directory`
 * total more than `maxBytes`, delete the least recently written until they total
 * at most 80% of it. Returns the number of bytes removed.
 */
uint64_t trimDirectory(const std::string& directory, uint64_t maxBytes);

}  // namespace omni
