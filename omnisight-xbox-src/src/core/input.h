// Controller input: the raw pad state a host reports each frame, and the
// mapper that turns it into the values the app acts on (dead zones, response
// curve, button edges, auto-repeat for menu navigation, accessibility swaps).
#pragma once

#include <cstdint>

#include "core/math.h"

namespace omni {

enum Button : uint32_t {
  kButtonA = 1u << 0,
  kButtonB = 1u << 1,
  kButtonX = 1u << 2,
  kButtonY = 1u << 3,
  kButtonLB = 1u << 4,
  kButtonRB = 1u << 5,
  kButtonView = 1u << 6,
  kButtonMenu = 1u << 7,
  kButtonLStick = 1u << 8,
  kButtonRStick = 1u << 9,
  kButtonDUp = 1u << 10,
  kButtonDDown = 1u << 11,
  kButtonDLeft = 1u << 12,
  kButtonDRight = 1u << 13,
};

/** One frame of pad state. Sticks are -1..1 with +y pushed away from the player; triggers 0..1. */
struct GamepadState {
  bool connected = false;
  float lx = 0, ly = 0, rx = 0, ry = 0;
  float lt = 0, rt = 0;
  uint32_t buttons = 0;
};

struct InputSettings {
  bool invertTiltY = false;
  /** Southpaw: the right stick moves, the left stick looks. */
  bool swapSticks = false;
  /** Radial dead zone as a fraction of full deflection. */
  float deadZone = 0.16f;
  /** Camera speed multiplier, 0.25..2. */
  float sensitivity = 1.0f;
};

/** What the app reads each frame. */
struct InputFrame {
  bool connected = false;
  Vec2 move;         // pan, after dead zone and curve
  Vec2 look;         // orbit / tilt, after dead zone, curve and invert
  float zoom = 0;    // +1 zoom in (right trigger) .. -1 zoom out
  uint32_t held = 0;
  uint32_t pressed = 0;   // went down this frame
  uint32_t released = 0;  // went up this frame
  /** Menu navigation steps this frame, with auto-repeat: -1, 0 or +1 per axis (+y is down the list). */
  int navX = 0, navY = 0;
  /** True on any frame with meaningful input; the app uses it to wake idle UI. */
  bool anyActivity = false;

  bool wasPressed(Button b) const { return (pressed & b) != 0; }
  bool isHeld(Button b) const { return (held & b) != 0; }
};

class InputMapper {
 public:
  InputFrame update(const GamepadState& state, double dtSeconds, const InputSettings& settings);
  void reset();

 private:
  struct Repeat {
    int direction = 0;
    double timer = 0;
  };
  int stepRepeat(Repeat* repeat, int direction, double dt);

  uint32_t previousButtons_ = 0;
  bool hadState_ = false;
  Repeat repeatX_, repeatY_;
};

/** Radial dead zone with rescale, then a response curve that keeps small deflections fine. */
Vec2 shapeStick(float x, float y, float deadZone);

}  // namespace omni
