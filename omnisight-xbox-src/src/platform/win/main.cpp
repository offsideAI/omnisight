// The title's entry point on Xbox Series X|S and on Windows.
//
// GDK titles are Win32 programs on the console too: one window, a message
// loop, and process-lifetime (suspend / resume) notifications. The same file
// builds the Windows development host; console-only code is inside
// `#if defined(_GAMING_XBOX)`.
#include <windows.h>

#include <objbase.h>

#include <memory>
#include <string>

#include "core/app.h"
#include "platform/win/win_input.h"
#include "platform/win/win_narrator.h"
#include "render/d3d12/d3d12_renderer.h"

#if defined(_GAMING_XBOX)
#include <XGameRuntime.h>
#include <appnotify.h>

#include "platform/common/http_curl.h"
#include "platform/win/xbox_services.h"
#else
#include <shlobj.h>

#include "platform/win/http_winhttp.h"
#endif

namespace {

using namespace omni;

struct Host {
  D3D12Renderer renderer;
  WinInput input;
  std::unique_ptr<App> app;
  FrameScene scene;
  bool running = true;
  bool minimized = false;
#if defined(_GAMING_XBOX)
  HANDLE suspendComplete = nullptr;
  HANDLE resumeSignal = nullptr;
#endif
};

Host* g_host = nullptr;

int64_t unixMsNow() {
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  const uint64_t ticks = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;  // 100 ns since 1601
  return static_cast<int64_t>(ticks / 10000ull) - 11644473600000ll;
}

void fatal(const std::string& message) {
  OutputDebugStringA(("Omnisight: " + message + "\n").c_str());
#if !defined(_GAMING_XBOX)
  MessageBoxA(nullptr, message.c_str(), "Omnisight", MB_OK | MB_ICONERROR);
#endif
}

#if !defined(_GAMING_XBOX)
std::string executableDirectory() {
  char path[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameA(nullptr, path, MAX_PATH);
  std::string directory(path, length);
  const size_t slash = directory.find_last_of("\\/");
  return slash == std::string::npos ? "." : directory.substr(0, slash);
}

StoragePaths desktopStoragePaths() {
  StoragePaths paths;
  paths.assetsDir = executableDirectory() + "\\assets";
  char local[MAX_PATH] = {};
  if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local))) {
    const std::string base = std::string(local) + "\\Omnisight";
    paths.cacheDir = base + "\\cache";
    paths.settingsPath = base + "\\settings.cfg";
  }
  return paths;
}
#endif

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  Host* host = g_host;
  switch (message) {
    case WM_DESTROY:
      if (host) host->running = false;
      PostQuitMessage(0);
      return 0;
#if defined(_GAMING_XBOX)
    case WM_USER:
      // Suspend, as in the GDK samples: stop the GPU, save, tell the system we
      // are done, then block until it wakes us.
      if (host) {
        if (host->app) host->app->onSuspend();
        host->renderer.suspend();
        SetEvent(host->suspendComplete);
        WaitForSingleObject(host->resumeSignal, INFINITE);
        host->renderer.resume();
      }
      return 0;
#else
    case WM_SIZE:
      if (host) {
        host->minimized = wParam == SIZE_MINIMIZED;
        const int width = LOWORD(lParam), height = HIWORD(lParam);
        if (!host->minimized && width > 0 && height > 0 && host->app) {
          host->renderer.resize(width, height);
          host->app->resize(host->renderer.width(), host->renderer.height());
        }
      }
      return 0;
    case WM_KEYDOWN:
    case WM_KEYUP:
      if (host) host->input.onKey(wParam, message == WM_KEYDOWN);
      return 0;
    case WM_KILLFOCUS:
      if (host) host->input.onFocusLost();
      return 0;
#endif
    default:
      return DefWindowProcW(window, message, wParam, lParam);
  }
}

}  // namespace

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int showCommand) {
#if defined(_GAMING_XBOX)
  if (FAILED(XGameRuntimeInitialize())) return 1;
#else
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;  // SAPI narration
#endif

  Host host;
  g_host = &host;

  AppServices services;
#if defined(_GAMING_XBOX)
  services.profile = xboxDeviceProfile();
  services.paths = xboxStoragePaths();
  services.systemHighContrast = xboxHighContrastEnabled();
  int width = services.profile.renderWidth, height = services.profile.renderHeight;
#else
  services.paths = desktopStoragePaths();
  services.profile.name = "Windows";
  HIGHCONTRASTW contrast{};
  contrast.cbSize = sizeof(contrast);
  services.systemHighContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) && (contrast.dwFlags & HCF_HIGHCONTRASTON);
  int width = 1600, height = 900;
#endif

  WNDCLASSEXW windowClass{};
  windowClass.cbSize = sizeof(windowClass);
  windowClass.style = CS_HREDRAW | CS_VREDRAW;
  windowClass.lpfnWndProc = windowProc;
  windowClass.hInstance = instance;
  windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
  windowClass.lpszClassName = L"OmnisightWindow";
  if (!RegisterClassExW(&windowClass)) return 1;

#if defined(_GAMING_XBOX)
  const DWORD style = WS_POPUP;
  RECT rect{0, 0, width, height};
#else
  const DWORD style = WS_OVERLAPPEDWINDOW;
  RECT rect{0, 0, width, height};
  AdjustWindowRect(&rect, style, FALSE);
#endif
  const HWND window = CreateWindowExW(0, L"OmnisightWindow", L"Omnisight", style, CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                                      rect.bottom - rect.top, nullptr, nullptr, instance, nullptr);
  if (!window) return 1;
  ShowWindow(window, showCommand);
#if !defined(_GAMING_XBOX)
  RECT client{};
  GetClientRect(window, &client);
  width = client.right - client.left;
  height = client.bottom - client.top;
#endif

  std::string error;
  D3D12InitParams params;
  params.window = window;
  params.width = width;
  params.height = height;
#if !defined(NDEBUG)
  params.debugLayer = true;
#endif
  if (!host.renderer.initialize(params, &error)) {
    fatal("The graphics device could not be created. " + error);
    return 1;
  }

#if defined(_GAMING_XBOX)
  CurlHttpClient http(services.profile.maxConcurrentTileFetches + 4);
  std::unique_ptr<ITextInput> textInput = createXboxTextInput();
  services.textInput = textInput.get();

  host.suspendComplete = CreateEventExW(nullptr, nullptr, 0, EVENT_MODIFY_STATE | SYNCHRONIZE);
  host.resumeSignal = CreateEventExW(nullptr, nullptr, 0, EVENT_MODIFY_STATE | SYNCHRONIZE);
  static HWND s_window = window;
  PAPPSTATE_REGISTRATION registration = nullptr;
  RegisterAppStateChangeNotification(
      [](BOOLEAN quiesced, PVOID context) {
        Host* h = static_cast<Host*>(context);
        if (quiesced) {
          ResetEvent(h->suspendComplete);
          ResetEvent(h->resumeSignal);
          PostMessageW(s_window, WM_USER, 0, 0);
          // The system gives a title about a second to finish suspending.
          WaitForSingleObject(h->suspendComplete, INFINITE);
        } else {
          SetEvent(h->resumeSignal);
        }
      },
      &host, &registration);
#else
  WinHttpClient http(12);
#endif
  std::unique_ptr<INarrator> narrator = createNarrator();
  services.renderer = &host.renderer;
  services.http = &http;
  services.narrator = narrator.get();
  services.profile.renderWidth = width;
  services.profile.renderHeight = height;

  host.app = std::make_unique<App>(services);
  host.app->resize(width, height);
  if (!host.app->initialize(&error)) {
    fatal(error);
    return 1;
  }

  LARGE_INTEGER frequency, previous;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&previous);

  while (host.running) {
    MSG message;
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
      if (message.message == WM_QUIT) host.running = false;
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    if (!host.running) break;
#if defined(_GAMING_XBOX)
    pumpXboxTaskQueue();
#endif
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const double dt = static_cast<double>(now.QuadPart - previous.QuadPart) / static_cast<double>(frequency.QuadPart);
    previous = now;

    host.app->update(dt, host.input.poll(), unixMsNow());
    if (host.minimized) {
      Sleep(50);  // nothing to draw; keep data current without spinning
      continue;
    }
    host.app->buildFrame(&host.scene);
    host.renderer.render(host.scene);  // paced by vertical sync (Present) or the console's frame events
  }

  host.app->onSuspend();  // persists settings
  host.app.reset();       // releases GPU resources while the renderer is still alive
  g_host = nullptr;
#if defined(_GAMING_XBOX)
  XGameRuntimeUninitialize();
#else
  narrator.reset();
  CoUninitialize();
#endif
  return 0;
}
