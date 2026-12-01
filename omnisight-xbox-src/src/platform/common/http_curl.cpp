#include "platform/common/http_curl.h"

#if defined(_GAMING_XBOX)
#include <XCurl.h>
#else
#include <curl/curl.h>
#endif

namespace omni {

namespace {

constexpr size_t kMaxBodyBytes = 48u * 1024u * 1024u;  // the largest feed (all active TLEs) is about 2 MB

size_t onBody(char* data, size_t size, size_t count, void* user) {
  auto* body = static_cast<std::string*>(user);
  const size_t bytes = size * count;
  if (body->size() + bytes > kMaxBodyBytes) return 0;  // abort the transfer
  body->append(data, bytes);
  return bytes;
}

}  // namespace

std::string CurlHttpClient::defaultUserAgent() {
  return "omnisight-xbox/0.1 (+https://github.com/offsideAI/omnisight)";
}

CurlHttpClient::CurlHttpClient(int connections, std::string userAgent) : userAgent_(std::move(userAgent)) {
  curl_global_init(CURL_GLOBAL_DEFAULT);
  for (int i = 0; i < connections; ++i) threads_.emplace_back([this] { workerLoop(); });
}

CurlHttpClient::~CurlHttpClient() {
  std::deque<Request> abandoned;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    abandoned.swap(queue_);
  }
  wake_.notify_all();
  for (auto& t : threads_) t.join();
  // Every callback runs exactly once, even for requests that never started.
  for (Request& request : abandoned) {
    HttpResponse response;
    response.error = "Cancelled";
    request.callback(std::move(response));
  }
  curl_global_cleanup();
}

void CurlHttpClient::get(const std::string& url, HttpCallback callback) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stopping_) {
      queue_.push_back({url, std::move(callback)});
      wake_.notify_one();
      return;
    }
  }
  HttpResponse response;
  response.error = "Cancelled";
  callback(std::move(response));
}

void CurlHttpClient::workerLoop() {
  CURL* curl = curl_easy_init();
  for (;;) {
    Request request;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
      if (stopping_) break;
      request = std::move(queue_.front());
      queue_.pop_front();
    }
    HttpResponse response;
    if (!curl) {
      response.error = "HTTP client unavailable";
      request.callback(std::move(response));
      continue;
    }
    char errorText[CURL_ERROR_SIZE] = {0};
    curl_easy_reset(curl);
    curl_easy_setopt(curl, CURLOPT_URL, request.url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, onBody);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, userAgent_.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 4L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 25L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");  // whatever compression this build supports
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorText);
    // HTTPS only, certificates verified (libcurl's defaults, stated so they cannot drift).
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    const CURLcode code = curl_easy_perform(curl);
    if (code == CURLE_OK) {
      long status = 0;
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
      response.status = static_cast<int>(status);
    } else {
      response.status = 0;
      response.body.clear();
      response.error = errorText[0] ? errorText : curl_easy_strerror(code);
    }
    request.callback(std::move(response));
  }
  if (curl) curl_easy_cleanup(curl);
}

}  // namespace omni
