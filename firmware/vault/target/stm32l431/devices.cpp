#include "devices.hpp"

#include <cstring>

#include "knd/vault/crypto.hpp"

namespace knd::stm32 {

bool RtcClock::now(std::uint64_t& unix_s) noexcept {
  bool lost = true;
  std::uint32_t t = 0;
  if (!rtc_.power_lost(lost) || lost || !rtc_.read_unix(t)) return false;
  unix_s = t;
  return true;
}

bool RtcClock::set(std::uint64_t unix_s) noexcept {
  if (unix_s > 0xFFFFFFFFULL) return false;  // RV-3028 counter is 32-bit (year 2106)
  return rtc_.set_unix(static_cast<std::uint32_t>(unix_s));
}

bool AteccBinder::bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept {
  bool ok = se_.wake();
  ok = ok && se_.hmac(kBindSlot, in, 32U, out);
  (void)se_.sleep();
  if (!ok) knd::crypto::wipe(out, 32U);
  return ok;
}

#if defined(KND_INSECURE_DEV_BINDER)
bool InsecureDevBinder::bind(const std::uint8_t in[32], std::uint8_t out[32]) noexcept {
  std::uint8_t uid[12];
  const auto* p = reinterpret_cast<const volatile std::uint8_t*>(static_cast<std::uintptr_t>(0x1FFF7590U));
  for (int i = 0; i < 12; ++i) uid[i] = p[i];
  knd::crypto::hmac_sha256(uid, sizeof(uid), in, 32U, out);
  return true;
}
#endif

bool KeyDisplay::init() noexcept {
  ok_ = oled_.init();
  return ok_;
}

void KeyDisplay::show(const ui::Screen& s, bool on) noexcept {
  if (!ok_) {
    ok_ = oled_.init();  // module plugged in late, or a NACK at boot
    if (!ok_) return;
    have_last_ = false;
  }
  if (!on) {
    if (oled_.is_on()) (void)oled_.set_on(false);
    return;
  }
  if (!have_last_ || std::memcmp(&s, &last_, sizeof(s)) != 0) {
    ui::render(s, fb_);
    ok_ = oled_.show(fb_.panel());
    std::memcpy(&last_, &s, sizeof(s));
    have_last_ = ok_;
  }
  if (ok_ && !oled_.is_on()) ok_ = oled_.set_on(true);
}

}  // namespace knd::stm32
