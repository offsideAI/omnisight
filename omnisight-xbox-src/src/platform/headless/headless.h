// The headless host: the whole application running against the software
// renderer, a scripted controller and canned network responses. The automated
// end-to-end tests and the screenshot tool are built on it.
#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/app.h"
#include "render/soft/soft_renderer.h"

namespace omni {

/** Answers requests from handlers, synchronously. Unmatched URLs get a 404. */
class FixtureHttp final : public IHttpClient {
 public:
  using Handler = std::function<bool(const std::string& url, HttpResponse* response)>;

  /** Handlers are tried in the order they were added; the first to return true answers. */
  void addHandler(Handler handler) { handlers_.push_back(std::move(handler)); }
  /** Answer any URL containing `fragment` with `body` (status 200). */
  void addBody(const std::string& fragment, const std::string& body);
  /** Fail any URL containing `fragment` with a transport error. */
  void addFailure(const std::string& fragment);

  void get(const std::string& url, HttpCallback callback) override;

  std::vector<std::string> requests() const;
  size_t requestCount(const std::string& fragment) const;

 private:
  std::vector<Handler> handlers_;
  mutable std::mutex mutex_;
  std::vector<std::string> requests_;
};

/** Pull z, x, y out of an Esri-style ".../tile/{z}/{y}/{x}" URL. */
bool parseTileUrl(const std::string& url, int* z, int* x, int* y);
/** A 256x256 PNG whose colour depends on the tile address, with a dark border. */
std::string makeSyntheticTile(int z, int x, int y);

class LogNarrator final : public INarrator {
 public:
  void speak(const std::string& text, bool) override { spoken.push_back(text); }
  void stop() override {}
  std::vector<std::string> spoken;
};

/** Answers keyboard requests from a queue; an empty queue means the player cancelled. */
class ScriptedTextInput final : public ITextInput {
 public:
  void request(const std::string& title, const std::string& initial,
               std::function<void(bool, std::string)> done) override;
  std::deque<std::string> answers;
  std::vector<std::string> titles;
};

struct HeadlessOptions {
  int width = 1280, height = 720;
  std::string assetsDir;    // required
  std::string scratchDir;   // settings and cache; empty disables both
  int workerThreads = 0;    // 0 = everything inline and deterministic
  int64_t startUnixMs = 1796083200000;  // 2026-12-01 00:00:00 UTC
  bool syntheticTiles = true;
  /** Supply a different HTTP client (the live smoke test passes a real one). */
  IHttpClient* http = nullptr;
};

class HeadlessHost {
 public:
  explicit HeadlessHost(const HeadlessOptions& options);
  ~HeadlessHost();

  /** Create the app and load assets. */
  bool start(std::string* error);

  /** One frame: update with `pad`, build the scene, and (when `draw`) render it. */
  void frame(const GamepadState& pad, double dt = 1.0 / 60.0, bool draw = false);
  void frames(int count, const GamepadState& pad = connectedPad());
  /** Press and release buttons: one frame down, one frame up. */
  void press(uint32_t buttons);
  /** Hold a pad state for a number of seconds of app time. */
  void hold(const GamepadState& pad, double seconds);
  /** Run idle frames until nothing is loading or flying. Returns false on timeout. */
  bool settle(int maxFrames = 2000);
  /** Render the current state and write it as a PNG. */
  bool screenshot(const std::string& path);
  /** Render the current state without saving. */
  void draw();

  static GamepadState connectedPad() {
    GamepadState pad;
    pad.connected = true;
    return pad;
  }

  /** Destroy the app but keep the renderer, so tests can check that nothing was leaked. */
  void shutdown() { app_.reset(); }

  App& app() { return *app_; }
  SoftRenderer renderer;
  FixtureHttp http;
  LogNarrator narrator;
  ScriptedTextInput textInput;
  FrameScene scene;
  int64_t clockMs;

 private:
  HeadlessOptions options_;
  std::unique_ptr<App> app_;
};

}  // namespace omni
