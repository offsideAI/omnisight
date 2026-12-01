#include "platform/win/http_winhttp.h"

#include <windows.h>
#include <winhttp.h>

namespace omni {

namespace {

constexpr size_t kMaxBodyBytes = 48u * 1024u * 1024u;

std::wstring widen(const std::string& utf8) {
  if (utf8.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring wide(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &wide[0], length);
  return wide;
}

struct Handle {
  HINTERNET h = nullptr;
  ~Handle() {
    if (h) WinHttpCloseHandle(h);
  }
};

}  // namespace

WinHttpClient::WinHttpClient(int connections) {
  session_ = WinHttpOpen(L"omnisight-xbox/0.1 (+https://github.com/offsideAI/omnisight)", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (session_) {
    WinHttpSetTimeouts(static_cast<HINTERNET>(session_), 8000, 8000, 20000, 25000);
    DWORD decompression = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(static_cast<HINTERNET>(session_), WINHTTP_OPTION_DECOMPRESSION, &decompression, sizeof(decompression));
  }
  for (int i = 0; i < connections; ++i) threads_.emplace_back([this] { workerLoop(); });
}

WinHttpClient::~WinHttpClient() {
  std::deque<Request> abandoned;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    abandoned.swap(queue_);
  }
  wake_.notify_all();
  for (auto& t : threads_) t.join();
  for (Request& request : abandoned) {
    HttpResponse response;
    response.error = "Cancelled";
    request.callback(std::move(response));
  }
  if (session_) WinHttpCloseHandle(static_cast<HINTERNET>(session_));
}

void WinHttpClient::get(const std::string& url, HttpCallback callback) {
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

void WinHttpClient::workerLoop() {
  for (;;) {
    Request request;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
      if (stopping_) return;
      request = std::move(queue_.front());
      queue_.pop_front();
    }
    request.callback(perform(request.url));
  }
}

HttpResponse WinHttpClient::perform(const std::string& url) {
  HttpResponse response;
  if (!session_) {
    response.error = "HTTP client unavailable";
    return response;
  }
  const std::wstring wide = widen(url);
  wchar_t host[256] = {};
  wchar_t path[4096] = {};
  URL_COMPONENTS parts{};
  parts.dwStructSize = sizeof(parts);
  parts.lpszHostName = host;
  parts.dwHostNameLength = 255;
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = 4095;
  if (!WinHttpCrackUrl(wide.c_str(), static_cast<DWORD>(wide.size()), 0, &parts)) {
    response.error = "Bad URL";
    return response;
  }
  if (parts.nScheme != INTERNET_SCHEME_HTTPS) {
    response.error = "Only HTTPS is allowed";
    return response;
  }
  Handle connection, request;
  connection.h = WinHttpConnect(static_cast<HINTERNET>(session_), host, parts.nPort, 0);
  if (!connection.h) {
    response.error = "No connection";
    return response;
  }
  request.h = WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
  if (!request.h || !WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
      !WinHttpReceiveResponse(request.h, nullptr)) {
    response.error = "No connection";
    return response;
  }
  DWORD status = 0, statusSize = sizeof(status);
  WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                      WINHTTP_NO_HEADER_INDEX);
  for (;;) {
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(request.h, &available)) {
      response.body.clear();
      response.error = "Connection lost";
      return response;
    }
    if (available == 0) break;
    if (response.body.size() + available > kMaxBodyBytes) {
      response.body.clear();
      response.error = "Response too large";
      return response;
    }
    const size_t offset = response.body.size();
    response.body.resize(offset + available);
    DWORD read = 0;
    if (!WinHttpReadData(request.h, &response.body[offset], available, &read)) {
      response.body.clear();
      response.error = "Connection lost";
      return response;
    }
    response.body.resize(offset + read);
  }
  response.status = static_cast<int>(status);
  return response;
}

}  // namespace omni
