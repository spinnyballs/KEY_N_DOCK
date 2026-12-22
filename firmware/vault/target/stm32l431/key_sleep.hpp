#pragma once
// One sleep in STOP2 as main() does it between two rounds of its loop, with
// the auto-lock (D11, D1) kept going: the millisecond clock stands still in
// STOP2, so an open session never sleeps without the STM32's sleep timer set
// for the next lock. The Key then wakes by itself, locks, and sleeps on
// without a timer. If the timer can't be started, it locks first.
// The same goes for a secret in RAM without a session (an unfinished setup,
// typed words, a half-typed PIN: App::kSecretIdleMs). If the timer can't be
// started then, the Key stays awake until the app has dropped it.
//
// Kept apart from main() so that the host tests (tests/test_key_sleep.cpp)
// run these very steps. `Hw` is the chip there or here:
//   std::uint32_t now_ms();  void advance(std::uint32_t ms);  the millisecond clock
//   bool timer_start(std::uint32_t ms);  std::uint32_t timer_stop();  stm32::SleepTimer
//   std::uint32_t rtc_seconds();                              0 = no clock chip
//   void display_suspend();  void display_resume();
//   WakeSource stop2();                                       sleeps
#include <cstdint>

#include "knd/vault/app.hpp"
#include "stm32l431_hal.hpp"

namespace knd::stm32 {

struct SleepReport {
  bool slept = false;  // false: a lock is due first, or no timer (see above)
  WakeSource woke_by = WakeSource::kNone;
  std::uint32_t rtc_before = 0;  // clock chip readings around the sleep
  std::uint32_t rtc_after = 0;
};

template <typename Hw>
SleepReport sleep_once(vault::App& app, Hw& hw) noexcept {
  SleepReport r;
  const std::uint32_t armed_at = hw.now_ms();
  const std::uint32_t due = app.ms_until_lock(armed_at);
  if (due == 0U) return r;  // the next tick() locks; sleep after that
  const bool timer = due != vault::App::kNoLockDue && hw.timer_start(due);
  if (due != vault::App::kNoLockDue && !timer) {
    // Awake, the millisecond clock runs and tick() keeps the 10 min. Dropping
    // a setup at the first nap, 30 s after a press, would be the other way.
    if (!app.unlocked()) return r;
    // Before the display goes off: locking may write to flash and read the RTC.
    app.lock();
  }

  // RTC first, while the OLED still has its supply: on the shared bus an
  // unpowered module can pull I2C1 down.
  r.rtc_before = hw.rtc_seconds();
  hw.display_suspend();
  const std::uint32_t awake_ms = hw.now_ms() - armed_at;
  r.woke_by = hw.stop2();
  r.slept = true;
  const std::uint32_t since_armed = timer ? hw.timer_stop() : 0U;
  hw.display_resume();  // supply back (and I2C1 restarted) before the RTC is read
  r.rtc_after = hw.rtc_seconds();

  // The time asleep goes onto the millisecond clock. If the RTC could not be
  // read, or does not count, the app locks instead (App::on_wake). The RTC
  // counts whole seconds and can come out one short: the timer's own count is
  // the least it was. If the lock is still not due, the main loop comes back
  // here and arms the timer for the rest.
  hw.advance(app.on_wake(r.rtc_before, r.rtc_after, since_armed > awake_ms ? since_armed - awake_ms : 0U));
  app.tick(hw.now_ms());  // auto-lock and session timers first
  return r;
}

}  // namespace knd::stm32
