// Everything the portable core needs from the machine it runs on. Each host
// (Xbox GDK, Windows desktop, the headless test host) supplies one
// implementation of each interface; the core never includes a platform header.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace omni {

// ---- HTTP -------------------------------------------------------------------

struct HttpResponse {
  int status = 0;     // HTTP status, or 0 when the request never completed
  std::string body;   // raw bytes
  std::string error;  // transport error text when status == 0
  bool ok() const { return status >= 200 && status < 300; }
};

using HttpCallback = std::function<void(HttpResponse&&)>;

class IHttpClient {
 public:
  virtual ~IHttpClient() = default;
  /** Start a GET. The callback runs exactly once, on any thread. */
  virtual void get(const std::string& url, HttpCallback callback) = 0;
};

// ---- Accessibility: screen narration ------------------------------------------

class INarrator {
 public:
  virtual ~INarrator() = default;
  /** Speak `text`. With `interrupt`, drop whatever is still being spoken first. */
  virtual void speak(const std::string& text, bool interrupt) = 0;
  virtual void stop() = 0;
};

// ---- Text entry (the system virtual keyboard on Xbox) -------------------------

class ITextInput {
 public:
  virtual ~ITextInput() = default;
  /**
   * Ask the user for a line of text. `done` runs on the main thread from
   * `App::update`'s platform pump; `accepted` is false when they cancelled.
   */
  virtual void request(const std::string& title, const std::string& initial,
                       std::function<void(bool accepted, std::string text)> done) = 0;
};

// ---- Device profile -----------------------------------------------------------

/** What the console can afford. Chosen once at start-up by the host. */
struct DeviceProfile {
  std::string name = "generic";
  int renderWidth = 1920;
  int renderHeight = 1080;
  /** Imagery tiles kept decoded in memory. */
  int tileCacheCapacity = 512;
  int maxConcurrentTileFetches = 8;
  /** Worker threads for decode / parse / propagation. 0 runs jobs inline (tests). */
  int workerThreads = 4;
  /** Screen-space error, in pixels, a tile may show before it is refined. */
  double tileErrorThresholdPx = 1.6;
  int maxSprites = 60000;
  /** Budget for imagery kept on disk between sessions. */
  uint64_t diskCacheBytes = 512ull * 1024 * 1024;

  static DeviceProfile seriesX() {
    DeviceProfile p;
    p.name = "Xbox Series X";
    p.renderWidth = 3840;
    p.renderHeight = 2160;
    p.tileCacheCapacity = 1536;
    p.maxConcurrentTileFetches = 12;
    p.workerThreads = 6;
    p.tileErrorThresholdPx = 1.4;
    p.diskCacheBytes = 1024ull * 1024 * 1024;
    return p;
  }
  static DeviceProfile seriesS() {
    DeviceProfile p;
    p.name = "Xbox Series S";
    p.renderWidth = 2560;
    p.renderHeight = 1440;
    p.tileCacheCapacity = 768;
    p.maxConcurrentTileFetches = 10;
    p.workerThreads = 6;
    p.tileErrorThresholdPx = 1.6;
    return p;
  }
};

/** Where files live on this host. Directories end without a slash. */
struct StoragePaths {
  std::string assetsDir;  // read-only packaged assets
  std::string cacheDir;   // tiles and provider responses; may be wiped at any time
  std::string settingsPath;
};

// ---- Threads ------------------------------------------------------------------

/** Work posted from any thread, run later on the thread that calls `drain`. */
class MainQueue {
 public:
  void post(std::function<void()> fn) {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.push_back(std::move(fn));
  }
  /** Run everything queued so far. Returns how many ran. */
  size_t drain() {
    std::deque<std::function<void()>> batch;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      batch.swap(queue_);
    }
    for (auto& fn : batch) fn();
    return batch.size();
  }

 private:
  std::mutex mutex_;
  std::deque<std::function<void()>> queue_;
};

/** A fixed pool of worker threads. With zero workers, `run` executes inline. */
class JobSystem {
 public:
  explicit JobSystem(int workers);
  ~JobSystem();
  JobSystem(const JobSystem&) = delete;
  JobSystem& operator=(const JobSystem&) = delete;

  void run(std::function<void()> job);
  /** Jobs queued or running right now. */
  int pending() const;

 private:
  void workerLoop();

  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<std::function<void()>> queue_;
  std::vector<std::thread> threads_;
  int active_ = 0;
  bool stopping_ = false;
};

}  // namespace omni
