// HTTP over libcurl. On Xbox the GDK ships libcurl as "XCurl" with the same
// API, so this one client serves the console, and the desktop test tools.
#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/services.h"

namespace omni {

class CurlHttpClient final : public IHttpClient {
 public:
  /** `connections` worker threads, each keeping its connections alive between requests. */
  explicit CurlHttpClient(int connections = 8, std::string userAgent = defaultUserAgent());
  ~CurlHttpClient() override;
  CurlHttpClient(const CurlHttpClient&) = delete;
  CurlHttpClient& operator=(const CurlHttpClient&) = delete;

  void get(const std::string& url, HttpCallback callback) override;

  /** Identifies the client to providers, with a contact URL, as their terms ask. */
  static std::string defaultUserAgent();

 private:
  struct Request {
    std::string url;
    HttpCallback callback;
  };
  void workerLoop();

  std::string userAgent_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Request> queue_;
  std::vector<std::thread> threads_;
  bool stopping_ = false;
};

}  // namespace omni
