#if defined(_GAMING_XBOX)

#include "platform/win/xbox_services.h"

#include <windows.h>

#include <XAccessibility.h>
#include <XGameUI.h>
#include <XPersistentLocalStorage.h>
#include <XSystem.h>
#include <XTaskQueue.h>

#include <string>
#include <vector>

namespace omni {

namespace {

XTaskQueueHandle taskQueue() {
  static XTaskQueueHandle queue = nullptr;
  if (!queue) {
    // Work on the system thread pool; completions wait until the main thread asks for them.
    XTaskQueueCreate(XTaskQueueDispatchMode::ThreadPool, XTaskQueueDispatchMode::Manual, &queue);
  }
  return queue;
}

class XboxTextInput final : public ITextInput {
 public:
  void request(const std::string& title, const std::string& initial, std::function<void(bool, std::string)> done) override {
    struct Context {
      XAsyncBlock async{};
      std::function<void(bool, std::string)> done;
    };
    auto* context = new Context;
    context->done = std::move(done);
    context->async.queue = taskQueue();
    context->async.context = context;
    context->async.callback = [](XAsyncBlock* async) {
      std::unique_ptr<Context> owned(static_cast<Context*>(async->context));
      uint32_t size = 0;
      if (FAILED(XGameUiShowTextEntryResultSize(async, &size)) || size == 0) {
        owned->done(false, "");  // cancelled
        return;
      }
      std::vector<char> buffer(size);
      uint32_t used = 0;
      if (FAILED(XGameUiShowTextEntryResult(async, size, buffer.data(), &used))) {
        owned->done(false, "");
        return;
      }
      owned->done(true, std::string(buffer.data()));
    };
    const HRESULT hr = XGameUiShowTextEntryAsync(&context->async, title.c_str(), "", initial.c_str(),
                                                 XGameUiTextEntryInputScope::Search, 64);
    if (FAILED(hr)) {
      std::unique_ptr<Context> owned(context);
      owned->done(false, "");
    }
  }
};

std::string moduleDirectory() {
  char path[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameA(nullptr, path, MAX_PATH);
  std::string directory(path, length);
  const size_t slash = directory.find_last_of("\\/");
  return slash == std::string::npos ? "." : directory.substr(0, slash);
}

}  // namespace

std::unique_ptr<ITextInput> createXboxTextInput() {
  return std::make_unique<XboxTextInput>();
}

void pumpXboxTaskQueue() {
  while (XTaskQueueDispatch(taskQueue(), XTaskQueuePort::Completion, 0)) {
  }
}

DeviceProfile xboxDeviceProfile() {
  switch (XSystemGetDeviceType()) {
    case XSystemDeviceType::XboxScarlettLockhart:
      return DeviceProfile::seriesS();
    case XSystemDeviceType::XboxScarlettAnaconda:
    case XSystemDeviceType::XboxScarlettDevkit:
      return DeviceProfile::seriesX();
    default:
      return DeviceProfile::seriesS();  // unknown hardware: assume the smaller budget
  }
}

StoragePaths xboxStoragePaths() {
  StoragePaths paths;
  paths.assetsDir = moduleDirectory() + "\\assets";
  // Settings must survive: persistent local storage. Its size is declared in MicrosoftGame.config.
  size_t size = 0;
  if (SUCCEEDED(XPersistentLocalStorageGetPathSize(&size)) && size > 0) {
    std::vector<char> buffer(size);
    size_t used = 0;
    if (SUCCEEDED(XPersistentLocalStorageGetPath(size, buffer.data(), &used))) {
      paths.settingsPath = std::string(buffer.data()) + "\\settings.cfg";
    }
  }
  // Tiles and orbital elements are only a cache: the temp drive, which the system may clear.
  paths.cacheDir = "T:\\omnisight-cache";
  return paths;
}

bool xboxHighContrastEnabled() {
  return XHighContrastGetMode() != XHighContrastMode::Unset;
}

}  // namespace omni

#endif
