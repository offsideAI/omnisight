#include "platform/win/win_input.h"

#include <cmath>

#if __has_include(<GameInput.h>)
#include <GameInput.h>
#define OMNISIGHT_GAMEINPUT 1
#else
#include <xinput.h>
#define OMNISIGHT_GAMEINPUT 0
#endif

namespace omni {

struct WinInput::Impl {
#if OMNISIGHT_GAMEINPUT
  IGameInput* gameInput = nullptr;
#endif
  bool keys[256] = {};
  bool keyboardUsed = false;
};

WinInput::WinInput() : impl_(new Impl) {
#if OMNISIGHT_GAMEINPUT
  if (FAILED(GameInputCreate(&impl_->gameInput))) impl_->gameInput = nullptr;
#endif
}

WinInput::~WinInput() {
#if OMNISIGHT_GAMEINPUT
  if (impl_->gameInput) impl_->gameInput->Release();
#endif
  delete impl_;
}

void WinInput::onKey(WPARAM virtualKey, bool down) {
  if (virtualKey < 256) {
    impl_->keys[virtualKey] = down;
    if (down) impl_->keyboardUsed = true;
  }
}

void WinInput::onFocusLost() {
  for (bool& key : impl_->keys) key = false;
}

GamepadState WinInput::poll() {
  GamepadState state;

#if OMNISIGHT_GAMEINPUT
  if (impl_->gameInput) {
    // No device filter: the most recent reading from any gamepad. That is what
    // lets a second controller take over, and what Xbox Copilot relies on.
    IGameInputReading* reading = nullptr;
    if (SUCCEEDED(impl_->gameInput->GetCurrentReading(GameInputKindGamepad, nullptr, &reading)) && reading) {
      GameInputGamepadState pad{};
      if (reading->GetGamepadState(&pad)) {
        state.connected = true;
        state.lx = pad.leftThumbstickX;
        state.ly = pad.leftThumbstickY;
        state.rx = pad.rightThumbstickX;
        state.ry = pad.rightThumbstickY;
        state.lt = pad.leftTrigger;
        state.rt = pad.rightTrigger;
        const auto map = [&](GameInputGamepadButtons from, Button to) {
          if (pad.buttons & from) state.buttons |= to;
        };
        map(GameInputGamepadA, kButtonA);
        map(GameInputGamepadB, kButtonB);
        map(GameInputGamepadX, kButtonX);
        map(GameInputGamepadY, kButtonY);
        map(GameInputGamepadLeftShoulder, kButtonLB);
        map(GameInputGamepadRightShoulder, kButtonRB);
        map(GameInputGamepadView, kButtonView);
        map(GameInputGamepadMenu, kButtonMenu);
        map(GameInputGamepadLeftThumbstick, kButtonLStick);
        map(GameInputGamepadRightThumbstick, kButtonRStick);
        map(GameInputGamepadDPadUp, kButtonDUp);
        map(GameInputGamepadDPadDown, kButtonDDown);
        map(GameInputGamepadDPadLeft, kButtonDLeft);
        map(GameInputGamepadDPadRight, kButtonDRight);
      }
      reading->Release();
    }
  }
#else
  for (DWORD index = 0; index < XUSER_MAX_COUNT && !state.connected; ++index) {
    XINPUT_STATE pad{};
    if (XInputGetState(index, &pad) != ERROR_SUCCESS) continue;
    state.connected = true;
    const auto axis = [](SHORT v) { return std::fmax(-1.0f, static_cast<float>(v) / 32767.0f); };
    state.lx = axis(pad.Gamepad.sThumbLX);
    state.ly = axis(pad.Gamepad.sThumbLY);
    state.rx = axis(pad.Gamepad.sThumbRX);
    state.ry = axis(pad.Gamepad.sThumbRY);
    state.lt = pad.Gamepad.bLeftTrigger / 255.0f;
    state.rt = pad.Gamepad.bRightTrigger / 255.0f;
    const auto map = [&](WORD from, Button to) {
      if (pad.Gamepad.wButtons & from) state.buttons |= to;
    };
    map(XINPUT_GAMEPAD_A, kButtonA);
    map(XINPUT_GAMEPAD_B, kButtonB);
    map(XINPUT_GAMEPAD_X, kButtonX);
    map(XINPUT_GAMEPAD_Y, kButtonY);
    map(XINPUT_GAMEPAD_LEFT_SHOULDER, kButtonLB);
    map(XINPUT_GAMEPAD_RIGHT_SHOULDER, kButtonRB);
    map(XINPUT_GAMEPAD_BACK, kButtonView);
    map(XINPUT_GAMEPAD_START, kButtonMenu);
    map(XINPUT_GAMEPAD_LEFT_THUMB, kButtonLStick);
    map(XINPUT_GAMEPAD_RIGHT_THUMB, kButtonRStick);
    map(XINPUT_GAMEPAD_DPAD_UP, kButtonDUp);
    map(XINPUT_GAMEPAD_DPAD_DOWN, kButtonDDown);
    map(XINPUT_GAMEPAD_DPAD_LEFT, kButtonDLeft);
    map(XINPUT_GAMEPAD_DPAD_RIGHT, kButtonDRight);
  }
#endif

#if !defined(_GAMING_XBOX)
  // Development convenience: a keyboard stands in for a controller on a PC.
  //   WASD move, arrows look, Q/E zoom out/in, Enter A, Esc B, L layers (X),
  //   G go to (Y), Tab menu, V view, [ ] bumpers, F follow, N north, IJKM D-pad.
  if (impl_->keyboardUsed) {
    const bool* k = impl_->keys;
    state.connected = true;
    const auto add = [](float& axis, bool negative, bool positive) {
      if (negative) axis = -1.0f;
      if (positive) axis = 1.0f;
    };
    add(state.lx, k['A'], k['D']);
    add(state.ly, k['S'], k['W']);
    add(state.rx, k[VK_LEFT], k[VK_RIGHT]);
    add(state.ry, k[VK_DOWN], k[VK_UP]);
    if (k['E']) state.rt = 1.0f;
    if (k['Q']) state.lt = 1.0f;
    const auto map = [&](int key, Button to) {
      if (k[key]) state.buttons |= to;
    };
    map(VK_RETURN, kButtonA);
    map(VK_ESCAPE, kButtonB);
    map('L', kButtonX);
    map('G', kButtonY);
    map(VK_TAB, kButtonMenu);
    map('V', kButtonView);
    map(VK_OEM_4, kButtonLB);
    map(VK_OEM_6, kButtonRB);
    map('F', kButtonRStick);
    map('N', kButtonLStick);
    map('I', kButtonDUp);
    map('M', kButtonDDown);
    map('J', kButtonDLeft);
    map('K', kButtonDRight);
  }
#endif
  return state;
}

}  // namespace omni
