// HTTP over WinHTTP, for the Windows development build. (The console uses
// XCurl through platform/common/http_curl.)
#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/services.h"

namespace omni {

class WinHttpClient final : public IHttpClient {
 public:
  explicit WinHttpClient(int connections = 8);
  ~WinHttpClient() override;
  WinHttpClient(const WinHttpClient&) = delete;
  WinHttpClient& operator=(const WinHttpClient&) = delete;

  void get(const std::string& url, HttpCallback callback) override;

 private:
  struct Request {
    std::string url;
    HttpCallback callback;
  };
  void workerLoop();
  HttpResponse perform(const std::string& url);

  void* session_ = nullptr;  // HINTERNET
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Request> queue_;
  std::vector<std::thread> threads_;
  bool stopping_ = false;
};

}  // namespace omni
