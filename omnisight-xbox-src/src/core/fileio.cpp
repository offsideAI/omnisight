#include "core/fileio.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <vector>

namespace omni {

namespace fs = std::filesystem;

namespace {
/** UTF-8 text to a native path (std::filesystem::u8path is deprecated in C++20). */
fs::path toPath(const std::string& utf8) {
  return fs::path(std::u8string(utf8.begin(), utf8.end()));
}
}  // namespace

bool readFile(const std::string& path, std::string* out) {
  std::ifstream in(toPath(path), std::ios::binary);
  if (!in) return false;
  in.seekg(0, std::ios::end);
  const std::streamoff size = in.tellg();
  if (size < 0) return false;
  in.seekg(0, std::ios::beg);
  out->resize(static_cast<size_t>(size));
  if (size > 0) in.read(&(*out)[0], size);
  return static_cast<bool>(in) || in.eof();
}

bool readFileBytes(const std::string& path, std::vector<uint8_t>* out) {
  std::string text;
  if (!readFile(path, &text)) return false;
  out->assign(text.begin(), text.end());
  return true;
}

bool writeFile(const std::string& path, const std::string& bytes) {
  std::error_code ec;
  const fs::path target = toPath(path);
  if (target.has_parent_path()) fs::create_directories(target.parent_path(), ec);
  fs::path temporary = target;
  temporary += ".tmp";
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!out) return false;
  }
  fs::rename(temporary, target, ec);
  if (ec) {
    fs::remove(temporary, ec);
    return false;
  }
  return true;
}

double fileAgeSeconds(const std::string& path) {
  std::error_code ec;
  const auto written = fs::last_write_time(toPath(path), ec);
  if (ec) return -1.0;
  const auto age = fs::file_time_type::clock::now() - written;
  return std::chrono::duration<double>(age).count();
}

uint64_t trimDirectory(const std::string& directory, uint64_t maxBytes) {
  struct Entry {
    fs::path path;
    uint64_t size;
    fs::file_time_type written;
  };
  std::vector<Entry> entries;
  uint64_t total = 0;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(toPath(directory), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
       it.increment(ec)) {
    std::error_code fileError;
    if (!it->is_regular_file(fileError) || fileError) continue;
    const uint64_t size = it->file_size(fileError);
    if (fileError) continue;
    const fs::file_time_type written = it->last_write_time(fileError);
    if (fileError) continue;
    entries.push_back({it->path(), size, written});
    total += size;
  }
  if (total <= maxBytes) return 0;
  std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.written < b.written; });
  const uint64_t target = maxBytes / 5 * 4;
  uint64_t removed = 0;
  for (const Entry& entry : entries) {
    if (total - removed <= target) break;
    std::error_code removeError;
    if (fs::remove(entry.path, removeError) && !removeError) removed += entry.size;
  }
  return removed;
}

}  // namespace omni
