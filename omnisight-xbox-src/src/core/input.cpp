#include "core/input.h"

namespace omni {

namespace {
constexpr double kRepeatDelay = 0.38;     // seconds before a held direction starts repeating
constexpr double kRepeatInterval = 0.09;  // seconds between repeats
constexpr float kNavThreshold = 0.55f;    // stick deflection that counts as a menu direction
}  // namespace

Vec2 shapeStick(float x, float y, float deadZone) {
  const float magnitude = std::sqrt(x * x + y * y);
  if (magnitude <= deadZone || magnitude <= 0.0f) return {};
  const float clamped = std::min(magnitude, 1.0f);
  // Rescale so motion starts from zero at the edge of the dead zone...
  const float normalized = (clamped - deadZone) / (1.0f - deadZone);
  // ...then blend linear with cubic: precise near the centre, full speed at the rim.
  const float curved = 0.35f * normalized + 0.65f * normalized * normalized * normalized;
  const float scale = curved / magnitude;
  return {x * scale, y * scale};
}

void InputMapper::reset() {
  previousButtons_ = 0;
  hadState_ = false;
  repeatX_ = {};
  repeatY_ = {};
}

int InputMapper::stepRepeat(Repeat* repeat, int direction, double dt) {
  if (direction == 0) {
    *repeat = {};
    return 0;
  }
  if (direction != repeat->direction) {
    repeat->direction = direction;
    repeat->timer = kRepeatDelay;
    return direction;
  }
  repeat->timer -= dt;
  if (repeat->timer <= 0.0) {
    repeat->timer += kRepeatInterval;
    if (repeat->timer < 0.0) repeat->timer = kRepeatInterval;  // long frame: do not burst
    return direction;
  }
  return 0;
}

InputFrame InputMapper::update(const GamepadState& state, double dt, const InputSettings& settings) {
  InputFrame frame;
  frame.connected = state.connected;
  if (!state.connected) {
    // A pad that disappears must not leave buttons "held" or fire edges when it returns.
    reset();
    return frame;
  }

  const float deadZone = clampValue(settings.deadZone, 0.05f, 0.5f);
  Vec2 left = shapeStick(state.lx, state.ly, deadZone);
  Vec2 right = shapeStick(state.rx, state.ry, deadZone);
  if (settings.swapSticks) std::swap(left, right);
  frame.move = left;
  frame.look = right;
  if (settings.invertTiltY) frame.look.y = -frame.look.y;

  const float triggerDead = 0.06f;
  const float rt = state.rt > triggerDead ? (state.rt - triggerDead) / (1.0f - triggerDead) : 0.0f;
  const float lt = state.lt > triggerDead ? (state.lt - triggerDead) / (1.0f - triggerDead) : 0.0f;
  frame.zoom = clampValue(rt - lt, -1.0f, 1.0f);

  frame.held = state.buttons;
  if (hadState_) {
    frame.pressed = state.buttons & ~previousButtons_;
    frame.released = ~state.buttons & previousButtons_;
  }
  // The first frame after (re)connection reports no edges: whatever is held was
  // pressed for another screen, or before we were listening.
  previousButtons_ = state.buttons;
  hadState_ = true;

  // Menu navigation: the D-pad, or the unshaped left stick past a firm threshold.
  int dirX = 0, dirY = 0;
  if (state.buttons & kButtonDLeft) dirX = -1;
  else if (state.buttons & kButtonDRight) dirX = 1;
  else if (state.lx <= -kNavThreshold) dirX = -1;
  else if (state.lx >= kNavThreshold) dirX = 1;
  if (state.buttons & kButtonDUp) dirY = -1;
  else if (state.buttons & kButtonDDown) dirY = 1;
  else if (state.ly >= kNavThreshold) dirY = -1;
  else if (state.ly <= -kNavThreshold) dirY = 1;
  frame.navX = stepRepeat(&repeatX_, dirX, dt);
  frame.navY = stepRepeat(&repeatY_, dirY, dt);

  frame.anyActivity = frame.pressed != 0 || frame.held != 0 || frame.zoom != 0.0f || frame.move.x != 0.0f ||
                      frame.move.y != 0.0f || frame.look.x != 0.0f || frame.look.y != 0.0f;
  return frame;
}

}  // namespace omni
