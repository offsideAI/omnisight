// Controller input on Windows and Xbox.
//
// With the GDK (console and PC) this reads GameInput, the input API the Xbox
// platform is built on. Without it (a plain Windows SDK or MinGW build) it
// falls back to XInput, plus a keyboard mapping so the app can be driven on a
// development PC with no controller attached.
#pragma once

#include <windows.h>

#include "core/input.h"

namespace omni {

class WinInput {
 public:
  WinInput();
  ~WinInput();
  WinInput(const WinInput&) = delete;
  WinInput& operator=(const WinInput&) = delete;

  /** The current state of whichever controller was used most recently. */
  GamepadState poll();

  /** Desktop only: feed key transitions from the window procedure. */
  void onKey(WPARAM virtualKey, bool down);
  void onFocusLost();

 private:
  struct Impl;
  Impl* impl_;
};

}  // namespace omni
