#include "knd/dock/board_rev_a.hpp"

namespace knd::dock::board {

int ButtonDecoder::debounce(Btn& b, bool raw, std::uint32_t now_ms) noexcept {
  if (raw != b.raw) {
    b.raw = raw;
    b.changed_ms = now_ms;
  }
  if (b.raw == b.stable || now_ms - b.changed_ms < kDebounceMs) return 0;
  b.stable = b.raw;
  return b.stable ? 1 : -1;
}

bool ButtonDecoder::update(bool restore_pressed, bool msc_pressed, std::uint32_t now_ms,
                           UiEvent& ev) noexcept {
  const int r = debounce(restore_, restore_pressed, now_ms);
  const int m = debounce(msc_, msc_pressed, now_ms);
  if (r > 0) {
    restore_.down_ms = now_ms;
    restore_.hold_fired = false;
  }
  if (restore_.stable && !restore_.hold_fired && now_ms - restore_.down_ms >= kHoldMs) {
    restore_.hold_fired = true;
    ev = UiEvent::kConfirm;
    return true;
  }
  if (r < 0 && !restore_.hold_fired) {
    ev = UiEvent::kNext;
    return true;
  }
  if (m > 0) {
    ev = UiEvent::kCancel;
    return true;
  }
  return false;
}

bool JoystickDecoder::pressed_edge(Line& l, bool raw, std::uint32_t now_ms) noexcept {
  if (raw != l.raw) {
    l.raw = raw;
    l.changed_ms = now_ms;
  }
  if (l.raw == l.stable || now_ms - l.changed_ms < kDebounceMs) return false;
  l.stable = l.raw;
  return l.stable;
}

bool JoystickDecoder::update(const Inputs& in, std::uint32_t now_ms, UiEvent& ev) noexcept {
  // Every line is debounced on every call; the first press edge wins.
  const bool u = pressed_edge(up_, in.up, now_ms);
  const bool d = pressed_edge(down_, in.down, now_ms);
  const bool l = pressed_edge(left_, in.left, now_ms);
  const bool r = pressed_edge(right_, in.right, now_ms);
  const bool c = pressed_edge(center_, in.center, now_ms);
  if (l) { ev = UiEvent::kCancel; return true; }
  if (c || r) { ev = UiEvent::kConfirm; return true; }
  if (u) { ev = UiEvent::kPrev; return true; }
  if (d) { ev = UiEvent::kNext; return true; }
  return false;
}

}  // namespace knd::dock::board
