#include "platform/headless/headless.h"

#include <cstdio>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "stb_image_write.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace omni {

void FixtureHttp::addBody(const std::string& fragment, const std::string& body) {
  addHandler([fragment, body](const std::string& url, HttpResponse* response) {
    if (url.find(fragment) == std::string::npos) return false;
    response->status = 200;
    response->body = body;
    return true;
  });
}

void FixtureHttp::addFailure(const std::string& fragment) {
  addHandler([fragment](const std::string& url, HttpResponse* response) {
    if (url.find(fragment) == std::string::npos) return false;
    response->status = 0;
    response->error = "No connection";
    return true;
  });
}

void FixtureHttp::get(const std::string& url, HttpCallback callback) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    requests_.push_back(url);
  }
  HttpResponse response;
  for (const Handler& handler : handlers_) {
    if (handler(url, &response)) {
      callback(std::move(response));
      return;
    }
  }
  response.status = 404;
  callback(std::move(response));
}

std::vector<std::string> FixtureHttp::requests() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return requests_;
}

size_t FixtureHttp::requestCount(const std::string& fragment) const {
  std::lock_guard<std::mutex> lock(mutex_);
  size_t count = 0;
  for (const std::string& url : requests_) {
    if (url.find(fragment) != std::string::npos) ++count;
  }
  return count;
}

bool parseTileUrl(const std::string& url, int* z, int* x, int* y) {
  const size_t at = url.find("/tile/");
  if (at == std::string::npos) return false;
  return std::sscanf(url.c_str() + at, "/tile/%d/%d/%d", z, y, x) == 3;
}

std::string makeSyntheticTile(int z, int x, int y) {
  constexpr int kSize = 256;
  std::vector<uint8_t> rgb(static_cast<size_t>(kSize) * kSize * 3);
  // A distinct, repeatable colour per tile: zoom sets the hue family, x/y vary it.
  const uint32_t h = static_cast<uint32_t>(z) * 2654435761u ^ static_cast<uint32_t>(x) * 40503u ^ static_cast<uint32_t>(y) * 69069u;
  const uint8_t base[3] = {static_cast<uint8_t>(60 + (h & 0x7F)), static_cast<uint8_t>(70 + ((h >> 8) & 0x7F)),
                           static_cast<uint8_t>(60 + ((h >> 16) & 0x7F))};
  for (int py = 0; py < kSize; ++py) {
    for (int px = 0; px < kSize; ++px) {
      uint8_t* p = &rgb[(static_cast<size_t>(py) * kSize + px) * 3];
      const bool border = px < 2 || py < 2 || px >= kSize - 2 || py >= kSize - 2;
      const bool check = ((px / 32) + (py / 32)) % 2 == 0;
      for (int k = 0; k < 3; ++k) p[k] = border ? 20 : static_cast<uint8_t>(check ? base[k] : base[k] * 3 / 4);
    }
  }
  std::string png;
  stbi_write_png_to_func(
      [](void* context, void* data, int size) { static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<size_t>(size)); },
      &png, kSize, kSize, 3, rgb.data(), kSize * 3);
  return png;
}

void ScriptedTextInput::request(const std::string& title, const std::string&, std::function<void(bool, std::string)> done) {
  titles.push_back(title);
  if (answers.empty()) {
    done(false, "");
    return;
  }
  std::string answer = answers.front();
  answers.pop_front();
  done(true, std::move(answer));
}

HeadlessHost::HeadlessHost(const HeadlessOptions& options) : clockMs(options.startUnixMs), options_(options) {
  if (options_.syntheticTiles) {
    http.addHandler([](const std::string& url, HttpResponse* response) {
      int z, x, y;
      if (!parseTileUrl(url, &z, &x, &y)) return false;
      response->status = 200;
      response->body = makeSyntheticTile(z, x, y);
      return true;
    });
  }
}

HeadlessHost::~HeadlessHost() = default;

bool HeadlessHost::start(std::string* error) {
  AppServices services;
  services.renderer = &renderer;
  services.http = options_.http ? options_.http : &http;
  services.narrator = &narrator;
  services.textInput = &textInput;
  services.profile.name = "Headless";
  services.profile.workerThreads = options_.workerThreads;
  services.profile.renderWidth = options_.width;
  services.profile.renderHeight = options_.height;
  services.paths.assetsDir = options_.assetsDir;
  if (!options_.scratchDir.empty()) {
    services.paths.cacheDir = options_.scratchDir + "/cache";
    services.paths.settingsPath = options_.scratchDir + "/settings.cfg";
  }
  app_ = std::make_unique<App>(services);
  app_->resize(options_.width, options_.height);
  return app_->initialize(error);
}

void HeadlessHost::frame(const GamepadState& pad, double dt, bool drawFrame) {
  clockMs += static_cast<int64_t>(dt * 1000.0 + 0.5);
  app_->update(dt, pad, clockMs);
  app_->buildFrame(&scene);
  if (drawFrame) renderer.render(scene);
}

void HeadlessHost::frames(int count, const GamepadState& pad) {
  for (int i = 0; i < count; ++i) frame(pad);
}

void HeadlessHost::press(uint32_t buttons) {
  GamepadState pad = connectedPad();
  pad.buttons = buttons;
  frame(pad);
  frame(connectedPad());
}

void HeadlessHost::hold(const GamepadState& pad, double seconds) {
  const int count = static_cast<int>(seconds * 60.0 + 0.5);
  for (int i = 0; i < count; ++i) frame(pad);
}

bool HeadlessHost::settle(int maxFrames) {
  int quiet = 0;
  for (int i = 0; i < maxFrames; ++i) {
    frame(connectedPad());
    quiet = app_->busy() ? 0 : quiet + 1;
    if (quiet >= 3) return true;
  }
  return false;
}

void HeadlessHost::draw() {
  app_->buildFrame(&scene);
  renderer.render(scene);
}

bool HeadlessHost::screenshot(const std::string& path) {
  draw();
  return renderer.savePng(path);
}

}  // namespace omni
