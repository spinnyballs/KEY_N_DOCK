// Host tests for the auto-lock while the Key sleeps (bring-up 3.6b).
//   The millisecond clock stands still in STOP2, so an open session needs
//   the sleep timer (LPTIM1) to wake the Key when the next lock is due. The
//   same goes for a secret in RAM without a session: a setup nobody finished,
//   half-typed words or a half-typed PIN are dropped after 10 min.
// Three parts: the timer's arithmetic, App::ms_until_lock() against the locks
// tick() really does, and whole sleeps with stm32::sleep_once(), the code
// main() runs, on a simulated Key with its own idea of the true time. The
// register writes are only proven on the chip.

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>

#include "check.hpp"
#include "key_sleep.hpp"
#include "sim_app.hpp"
#include "stm32l431_hal.hpp"

using knd::stm32::SleepReport;
using knd::stm32::WakeSource;
using knd::ui::Btn;
using knd::vault::App;
using View = App::View;

namespace {

// ------------------------------------------------------------------ ms <-> timer ticks

using knd::stm32::kSleepTimerMaxMs;
using knd::stm32::sleep_timer_least_ms;
using knd::stm32::sleep_timer_ticks;

void timer_ticks_round_up_and_are_clamped() {
  // 32 kHz / 128 = 250 Hz: 4 ms per tick, rounded up, plus one for the tick
  // that is already running when the counter starts.
  CHECK_EQ(sleep_timer_ticks(1U), 2U);
  CHECK_EQ(sleep_timer_ticks(4U), 2U);
  CHECK_EQ(sleep_timer_ticks(5U), 3U);
  CHECK_EQ(sleep_timer_ticks(90000U), 22501U);
  CHECK_EQ(sleep_timer_ticks(App::kAutoLockMs), 30001U);
  // Never 0: the reload value has to be above the compare value (0).
  CHECK(sleep_timer_ticks(0U) >= 1U);
  // 16 bits: a longer wait is cut, and the main loop arms the timer again.
  CHECK_EQ(kSleepTimerMaxMs, 262136U);
  CHECK(kSleepTimerMaxMs > App::kAutoLockMs);  // the longest wait the app can ask for in practice
  CHECK_EQ(sleep_timer_ticks(kSleepTimerMaxMs), 0xFFFFU);
  CHECK_EQ(sleep_timer_ticks(kSleepTimerMaxMs + 1U), 0xFFFFU);
  CHECK_EQ(sleep_timer_ticks(App::kSessionCapMs), 0xFFFFU);
  CHECK_EQ(sleep_timer_ticks(0xFFFFFFFFU), 0xFFFFU);
}

void timer_is_never_early_at_32_khz_and_its_lower_bound_holds() {
  for (std::uint32_t ms = 0; ms <= kSleepTimerMaxMs; ms += ms < 2000U ? 1U : 77U) {
    const std::uint32_t t = sleep_timer_ticks(ms);
    // Shortest real length: the first tick may be nearly over at the start.
    CHECK((t - 1U) * 4U >= ms);
    CHECK(t * 4U <= ms + 8U);
    // What the timer vouches for is true for the fastest LSI (34 kHz) ...
    const std::uint32_t least = sleep_timer_least_ms(static_cast<std::uint16_t>(t));
    CHECK(static_cast<std::uint64_t>(least) * 34U <= static_cast<std::uint64_t>(t - 1U) * 128U);
    // ... and close enough to the wait asked for that arming again for the
    // rest gets there in a few rounds.
    CHECK(least >= ms - ms / 16U - (ms > 0U ? 1U : 0U));
    CHECK(ms == 0U || least > 0U);
  }
  CHECK_EQ(sleep_timer_least_ms(0U), 0U);
  CHECK_EQ(sleep_timer_least_ms(1U), 0U);
  CHECK_EQ(sleep_timer_least_ms(0xFFFFU), 246716U);  // no overflow at the top
}

// ------------------------------------------------------------------ helpers on the simulated Key

constexpr const char* kPin = "UuDdEUDEUD";

void setup_vault(sim::KeyRig& k) {
  CHECK(k.pick("NEW VAULT"));
  k.presses(kPin);
  k.presses(kPin);
  CHECK(k.view() == View::kSetupWords);
  std::string words[24];
  for (int page = 0; page < 4; ++page) {
    for (int i = 0; i < 6; ++i) {
      const char* w = k.scr().lines[i] + 2;
      words[page * 6 + i] = *w == ' ' ? w + 1 : w;
    }
    k.press(Btn::kEnter);
  }
  for (int q = 0; q < 3; ++q) {
    unsigned pos = 1;
    CHECK(std::sscanf(k.scr().title, "WORD %u?", &pos) == 1);
    CHECK(k.pick(words[pos - 1U].c_str()));
  }
  k.press(Btn::kEnter);  // READY
  CHECK(k.view() == View::kHome);
}

// A new password with the name "A".
void add_entry(sim::KeyRig& k) {
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("5 WORDS"));
  CHECK(k.pick("(NONE)"));
  k.type_name("A");
  CHECK(k.view() == View::kNewPreview);
  CHECK(k.pick("SAVE"));
  k.press(Btn::kEnter);
  CHECK(k.view() == View::kEntry);
  k.press(Btn::kBack);
  CHECK(k.view() == View::kHome);
}

// A 2FA key half typed: text that a lock would throw away.
void start_text(sim::KeyRig& k) {
  CHECK(k.pick("+ NEW"));
  CHECK(k.pick("2FA ONLY"));
  k.type_name("N");
  k.type_text(knd::ui::TextPicker::Set::kBase32, "GEZD");
}

void open_vault(sim::KeyRig& k) {
  if (!k.a().display_on()) k.press(Btn::kUp);
  CHECK(k.view() == View::kLocked);
  k.presses(kPin);
  CHECK(k.session.unlocked());
  CHECK(k.view() == View::kHome);
}

// ------------------------------------------------------------------ ms_until_lock() against tick()

// Runs the clock from here to the lock and checks that ms_until_lock() said
// so all the way: the lock comes in the millisecond it named, not before.
void check_until_lock(sim::KeyRig& k, std::uint32_t expect_ms) {
  const std::uint32_t due = k.a().ms_until_lock(k.now);
  CHECK_EQ(due, expect_ms);
  if (due == App::kNoLockDue) return;
  const std::uint32_t lock_at = k.now + due;
  while (lock_at - k.now > 1U) {
    const std::uint32_t left = lock_at - k.now;
    k.now += left > 5000U ? 4999U : left > 7U ? 7U : 1U;
    k.a().tick(k.now);
    CHECK(k.session.unlocked());
    CHECK_EQ(k.a().ms_until_lock(k.now), lock_at - k.now);
  }
  k.now += 1U;
  CHECK_EQ(k.a().ms_until_lock(k.now), 0U);
  CHECK(k.session.unlocked());
  k.a().tick(k.now);
  CHECK(!k.session.unlocked());
  CHECK(!k.a().display_on());
  CHECK_EQ(k.a().ms_until_lock(k.now), App::kNoLockDue);
}

void ms_until_lock_names_the_moment_tick_locks() {
  sim::KeyRig k(21);
  CHECK_EQ(k.a().ms_until_lock(k.now), App::kNoLockDue);  // no vault yet
  setup_vault(k);
  add_entry(k);

  // Rule 1: 2 min without a press.
  k.press(Btn::kDown);
  check_until_lock(k, App::kAutoLockMs);
  CHECK(!k.shows("HOME"));

  // Late calls (the Key was busy, or slept): still "due now", never a wrap.
  open_vault(k);
  CHECK_EQ(k.a().ms_until_lock(k.now + App::kAutoLockMs + 1U), 0U);
  CHECK_EQ(k.a().ms_until_lock(k.now + App::kMaxSleepMs), 0U);

  // Rule 2: 30 s after typing, whatever is pressed after it.
  CHECK(k.pick("A"));
  CHECK(k.pick("TYPE PASS"));
  CHECK(k.comms.powered());
  CHECK_EQ(k.a().ms_until_lock(k.now), App::kLockAfterTypeMs);
  k.press(Btn::kBack, 10000U);
  check_until_lock(k, App::kLockAfterTypeMs - 10000U);

  // Rule 3: 10 min in all, whatever is pressed.
  open_vault(k);
  const std::uint32_t opened = k.now;
  while (k.now - opened < App::kSessionCapMs - 50000U) k.press(Btn::kDown, 50000U);
  CHECK(k.session.unlocked());
  check_until_lock(k, 50000U);

  // Across the wrap of the millisecond clock (49.7 days).
  k.now = 0xFFFFFFFFU - 60000U;
  k.a().tick(k.now);
  open_vault(k);
  k.press(Btn::kDown);
  check_until_lock(k, App::kAutoLockMs);
}

// Text that isn't saved yet holds rules 2 and 3 back, 20 min at the latest.
// Rule 1 stays. ms_until_lock() has to know, or the Key would sleep too long.
void ms_until_lock_knows_about_unsaved_text() {
  sim::KeyRig k(27);
  setup_vault(k);
  add_entry(k);
  k.press(Btn::kEnterLong);
  open_vault(k);
  CHECK(k.pick("A"));
  CHECK(k.pick("TYPE PASS"));
  k.press(Btn::kBack);
  start_text(k);
  k.press(Btn::kDown, 60000U);  // the 30 s are long over
  CHECK(k.session.unlocked());
  check_until_lock(k, App::kAutoLockMs);

  open_vault(k);
  const std::uint32_t opened = k.now;
  start_text(k);
  while (k.now - opened < App::kTypingCapMs - 100000U) {
    k.press(Btn::kDown, 50000U);
    CHECK_EQ(k.a().ms_until_lock(k.now), std::min(App::kAutoLockMs + 0U, App::kTypingCapMs - (k.now - opened)));
  }
  CHECK(k.session.unlocked());
  check_until_lock(k, App::kTypingCapMs - (k.now - opened));

  // Given up after the 10 min: 30 s from then, whatever is pressed.
  open_vault(k);
  const std::uint32_t again = k.now;
  start_text(k);
  while (k.now - again < App::kSessionCapMs + 60000U) k.press(Btn::kDown, 50000U);
  for (int i = 0; i < 40 && k.view() != View::kHome; ++i) k.press(Btn::kBack, 10U);  // deletes it all, then leaves
  CHECK(k.view() == View::kHome);
  CHECK(k.a().ms_until_lock(k.now) <= App::kLockAfterTypeMs);
  check_until_lock(k, k.a().ms_until_lock(k.now));
}

void a_dock_transfer_holds_the_lock_back() {
  // tick() does not auto-lock during a transfer with the Dock, so no lock is
  // due then either (the display stays on, and the Key does not sleep).
  sim::KeyRig k(22);
  setup_vault(k);
  std::uint8_t subkey[32], k_dock[32] = {7};
  CHECK(k.session.derive_subkey("KND-KDOCK-v1", subkey) == knd::vault::Status::kOk);
  CHECK(k.config.seal_k_dock(subkey, k_dock, k.trng) == knd::vault::Status::kOk);
  k.a().on_dock(true, k.now);
  CHECK(k.view() == View::kCheckin);  // the check-in on docking, waiting for an answer
  CHECK_EQ(k.a().ms_until_lock(k.now), App::kNoLockDue);
  k.a().on_dock(false, k.now);
  CHECK_EQ(k.a().ms_until_lock(k.now), App::kAutoLockMs);
}

void lock_only_touches_an_open_session() {
  sim::KeyRig k(23);
  const View before = k.view();
  k.a().lock();  // no vault yet: the setup menu stays
  CHECK(k.view() == before);
  (void)k.pick("NEW VAULT");
  k.presses("UuDd");
  k.a().lock();  // a setup in progress has its own limit (10 min)
  CHECK(k.view() == View::kSetupPin);
  CHECK_EQ(k.a().ms_until_lock(k.now), App::kSecretIdleMs);
  k.press(Btn::kBack);
  CHECK_EQ(k.a().ms_until_lock(k.now), App::kNoLockDue);
  k.press(Btn::kBack);
  setup_vault(k);
  k.a().lock();
  CHECK(!k.session.unlocked());
  CHECK(k.view() == View::kLocked);
  CHECK(!k.a().display_on());
  CHECK_EQ(k.strikes.outstanding(), 0U);  // an ordinary lock
}

// The third value of on_wake(): the timer knows that the sleep was at least
// this long.
void the_timer_is_a_lower_bound_for_the_time_asleep() {
  sim::KeyRig k(24);
  setup_vault(k);
  k.a().rtc_reading(5000U, k.now);
  k.advance(App::kDisplayOffMs + 1000U, 1000U);
  CHECK_EQ(k.a().on_wake(5031U, 5051U, 15000U), 20000U);  // the clock chip saw more: it counts
  k.now += 20000U;
  k.a().tick(k.now);
  k.advance(1000U, 100U);
  CHECK_EQ(k.a().on_wake(5052U, 5061U, 9400U), 9400U);  // whole seconds: the chip came out short
  k.now += 9400U;
  k.a().tick(k.now);
  CHECK(k.session.unlocked());
  // Time not known: locked at once, whatever the timer says.
  CHECK_EQ(k.a().on_wake(5062U, 0U, 9400U), 0U);
  CHECK(!k.session.unlocked());
  // More than the hidden second short: the clock chip stopped in this sleep.
  k.press(Btn::kUp);
  open_vault(k);
  k.advance(1000U, 100U);
  CHECK_EQ(k.a().on_wake(5063U, 5071U, 9400U), 0U);
  CHECK(!k.session.unlocked());
}

// ------------------------------------------------------------------ whole sleeps

// The Key's surroundings with the true time. Awake, both the true time and
// the millisecond clock (k.now) run; in STOP2 only the true time does.
struct SleepRig {
  enum class Chip { kCounting, kMissing, kStopped, kStopsInSleep, kDiesInSleep };

  explicit SleepRig(sim::KeyRig& key, Chip c, std::uint32_t lsi = 32000U, std::uint32_t phase = 0U)
      : k(key), chip(c), lsi_hz(lsi), phase_us(phase) {
    k.a().rtc_reading(rtc_seconds(), k.now);  // main(): the first reading, right after begin()
  }

  // ---- what stm32::sleep_once() uses
  std::uint32_t now_ms() { return k.now; }
  void advance(std::uint32_t ms) {
    k.now += ms;
    ahead_us -= static_cast<std::int64_t>(ms) * 1000;
  }
  bool timer_start(std::uint32_t ms) {
    CHECK(supply);  // before the display goes off: a failure locks, and that needs the bus
    CHECK(!timer_on);
    ++timer_starts;
    awake(timer_dead ? 250U : 8U);  // waiting for LSI, ARROK and the first tick
    if (timer_dead) return false;
    ticks = sleep_timer_ticks(ms);
    timer_on = true;
    armed_us = true_us();
    fires_us = true_us() + static_cast<std::int64_t>(ticks) * 128 * 1000000 / lsi_hz;
    return true;
  }
  std::uint32_t timer_stop() {
    CHECK(timer_on);
    timer_on = false;
    if (true_us() >= fires_us) return sleep_timer_least_ms(ticks);
    return sleep_timer_least_ms(static_cast<std::uint16_t>((true_us() - armed_us) * lsi_hz / 128000000));
  }
  std::uint32_t rtc_seconds() {
    CHECK(supply);  // an unpowered OLED can hold the shared bus down
    if (chip == Chip::kMissing || (chip == Chip::kDiesInSleep && sleeps > 0)) return 0U;
    if (chip == Chip::kStopped) return 5000U;
    const std::int64_t t = chip == Chip::kStopsInSleep && sleeps > 0 ? stopped_us : true_us();
    return 5000U + static_cast<std::uint32_t>((t + phase_us) / 1000000);
  }
  void display_suspend() {
    CHECK(supply);
    CHECK(!k.a().display_on());
    supply = false;
    awake(suspend_ms);
  }
  void display_resume() {
    CHECK(!supply);
    supply = true;
    awake(50U);
  }
  WakeSource stop2() {
    CHECK(!supply);
    // Never asleep with the vault open, or with a secret in RAM, and no timer.
    CHECK_EQ(timer_on, k.a().ms_until_lock(k.now) != App::kNoLockDue);
    if (sleeps == 0) stopped_us = true_us();
    ++sleeps;
    note_lock();
    const bool timer_first = timer_on && (event_us == 0 || fires_us < event_us);
    if (!timer_first && event_us == 0) {
      for_good = true;  // nothing left that could wake it
      ahead_us += 3LL * 86400 * 1000000;
      return WakeSource::kNone;
    }
    const std::int64_t wake = timer_first ? fires_us : event_us;
    if (wake > true_us()) ahead_us += wake - true_us();
    if (timer_first && event_with_timer) return event;
    if (timer_first) {
      ++timer_wakes;
      return WakeSource::kTimer;
    }
    event_us = 0;
    return event;
  }

  // ---- the main loop around it (main.cpp)
  SleepReport loop_once() {
    awake(1U);
    k.a().tick(k.now);
    SleepReport r;
    if (!k.a().display_on() && !k.comms.powered()) r = knd::stm32::sleep_once(k.a(), *this);
    note_lock();
    return r;
  }
  void note_lock() {
    if (locked_us == 0 && !k.session.unlocked()) locked_us = true_us();
    if (dropped_us == 0 && k.a().ms_until_lock(k.now) == App::kNoLockDue) dropped_us = true_us();
  }
  // Leaves the Key alone until it sleeps with nothing left to wake it.
  void leave_alone() {
    left_us = true_us();
    for (int i = 0; i < 700000 && !for_good; ++i) (void)loop_once();
    CHECK(for_good);
  }
  // From the last press to the lock, in ms of true time.
  std::int64_t locked_after_ms() const { return (locked_us - left_us) / 1000; }
  // ... and until nothing secret was left in RAM.
  std::int64_t dropped_after_ms() const { return (dropped_us - left_us) / 1000; }

  std::int64_t true_us() const { return static_cast<std::int64_t>(k.now) * 1000 + ahead_us; }
  void awake(std::uint32_t ms) { k.now += ms; }

  sim::KeyRig& k;
  Chip chip;
  std::uint32_t lsi_hz;
  std::uint32_t phase_us;           // where in its second the clock chip is
  std::uint32_t suspend_ms = 3U;
  bool timer_dead = false;
  std::int64_t event_us = 0;        // one press (or Hall, USB) at this true time
  WakeSource event = WakeSource::kButtonUp;
  bool event_with_timer = false;    // the press comes in the same moment as the timer

  std::int64_t ahead_us = 0;        // true time minus the millisecond clock
  std::int64_t stopped_us = 0;
  std::int64_t armed_us = 0;
  std::int64_t fires_us = 0;
  std::uint16_t ticks = 0;
  bool timer_on = false;
  bool supply = true;
  bool for_good = false;
  int sleeps = 0;
  int timer_starts = 0;
  int timer_wakes = 0;
  std::int64_t left_us = 0;
  std::int64_t locked_us = 0;
  std::int64_t dropped_us = 0;
};

void check_end_state(SleepRig& r) {
  CHECK(r.for_good);                // back in STOP2 ...
  CHECK(!r.timer_on);               // ... with no timer running
  CHECK(!r.k.session.unlocked());   // locked
  CHECK(!r.k.a().display_on());     // display off
  CHECK(r.k.view() == View::kLocked);
  CHECK_EQ(r.k.a().index_size(), 0U);
  CHECK_EQ(r.k.strikes.outstanding(), 0U);
}

void left_alone_with_a_clock_chip(sim::KeyRig& k) {
  // Every corner of the LSI's range and of the clock chip's whole seconds.
  for (const std::uint32_t lsi : {32000U, 29500U, 34000U, 31040U, 32960U}) {
    for (const std::uint32_t phase : {0U, 5000U, 499999U, 999000U}) {
      open_vault(k);
      SleepRig r(k, SleepRig::Chip::kCounting, lsi, phase);
      r.leave_alone();
      check_end_state(r);
      // Up to 1 s early (the chip's whole seconds), late by the LSI's error.
      CHECK(r.locked_after_ms() >= 118900);
      CHECK(r.locked_after_ms() <= 128500);
      // Short by a second or by the LSI's error: armed again for the rest,
      // a few times at most.
      CHECK(r.timer_wakes >= 1 && r.timer_wakes <= 4);
      CHECK_EQ(r.timer_starts, r.timer_wakes);
    }
  }
}

void left_alone_with_unsaved_text(sim::KeyRig& k) {
  for (const SleepRig::Chip c : {SleepRig::Chip::kCounting, SleepRig::Chip::kMissing, SleepRig::Chip::kStopped}) {
    open_vault(k);
    start_text(k);
    SleepRig r(k, c);
    r.leave_alone();
    check_end_state(r);
    CHECK(r.locked_after_ms() >= 114500 && r.locked_after_ms() <= 128500);
  }
}

void left_alone_without_a_clock_chip(sim::KeyRig& k) {
  // The first boards: the time asleep is not known, so the one timer wake
  // locks at once.
  for (const std::uint32_t lsi : {32000U, 29500U, 34000U}) {
    open_vault(k);
    SleepRig r(k, SleepRig::Chip::kMissing, lsi);
    r.leave_alone();
    check_end_state(r);
    CHECK_EQ(r.timer_wakes, 1);
    CHECK_EQ(r.sleeps, 2);
    CHECK(r.locked_after_ms() >= 114500 && r.locked_after_ms() <= 128500);
  }
}

void left_alone_with_a_stopped_or_failing_clock_chip(sim::KeyRig& k) {
  for (const SleepRig::Chip c :
       {SleepRig::Chip::kStopped, SleepRig::Chip::kStopsInSleep, SleepRig::Chip::kDiesInSleep}) {
    for (const std::uint32_t lsi : {32000U, 29500U, 34000U}) {
      open_vault(k);
      SleepRig r(k, c, lsi);
      r.leave_alone();
      check_end_state(r);
      CHECK(r.timer_wakes >= 1 && r.timer_wakes <= 4);
      CHECK(r.locked_after_ms() >= 114500 && r.locked_after_ms() <= 128500);
    }
  }
}

void without_a_timer_it_locks_before_it_sleeps(sim::KeyRig& k) {
  for (const SleepRig::Chip c : {SleepRig::Chip::kCounting, SleepRig::Chip::kMissing}) {
    open_vault(k);
    SleepRig r(k, c);
    r.timer_dead = true;
    r.leave_alone();
    check_end_state(r);
    CHECK_EQ(r.timer_wakes, 0);
    CHECK_EQ(r.sleeps, 1);
    CHECK(r.locked_after_ms() >= 30000 && r.locked_after_ms() <= 31000);  // when the display went off
  }
}

void the_session_cap_wakes_it_too(sim::KeyRig& k) {
  open_vault(k);
  SleepRig r(k, SleepRig::Chip::kCounting);
  const std::uint32_t opened = k.now;
  while (k.now - opened < App::kSessionCapMs - 40000U) k.press(Btn::kDown, 20000U);
  r.leave_alone();
  check_end_state(r);
  CHECK(r.locked_after_ms() >= 38900 && r.locked_after_ms() <= 42000);  // 10 min in all, not 2 min from here
}

void a_press_in_between_does_not_stop_the_lock(sim::KeyRig& k) {
  // A pocket press (or the Hall sensor) wakes the Key 40 s into the sleep.
  // The display stays off, and the lock still comes at 2 min.
  for (const WakeSource w : {WakeSource::kButtonDown, WakeSource::kVbus}) {
    open_vault(k);
    SleepRig r(k, SleepRig::Chip::kCounting, 32000U, 300000U);
    r.event_us = r.true_us() + 70LL * 1000000;
    r.event = w;
    r.leave_alone();
    check_end_state(r);
    CHECK(r.locked_after_ms() >= 118000 && r.locked_after_ms() <= 122000);
    CHECK_EQ(r.timer_starts, r.timer_wakes + 1);  // the wake in between switched one off early
  }
  // Without a clock chip that wake locks, as before.
  open_vault(k);
  SleepRig r(k, SleepRig::Chip::kMissing);
  r.event_us = r.true_us() + 70LL * 1000000;
  r.leave_alone();
  check_end_state(r);
  CHECK_EQ(r.timer_wakes, 0);
  CHECK(r.locked_after_ms() >= 70000 && r.locked_after_ms() <= 71000);
}

void wakes_by_something_else_do_not_hide_a_stopped_clock(sim::KeyRig& k) {
  // The clock chip stops in the first sleep, and USB wakes the Key every few
  // seconds, long before the timer runs out. The timer still knows how long
  // each sleep was, so the first of them locks.
  open_vault(k);
  SleepRig r(k, SleepRig::Chip::kStopsInSleep);
  r.event = WakeSource::kVbus;
  r.left_us = r.true_us();
  for (int i = 0; i < 400000 && r.locked_us == 0; ++i) {
    if (r.event_us == 0) r.event_us = r.true_us() + 45LL * 1000000;
    (void)r.loop_once();
  }
  CHECK_EQ(r.timer_wakes, 0);
  CHECK(r.locked_after_ms() >= 30000 && r.locked_after_ms() <= 91000);
  r.event_us = 0;
  r.leave_alone();
  check_end_state(r);
}

void a_press_together_with_the_timer_is_a_press(sim::KeyRig& k) {
  // The timer's part is done as well (locked before anything else), but the
  // report names the button, so main() asks for the hold and turns the
  // display on. That then shows the PIN screen.
  for (const SleepRig::Chip c : {SleepRig::Chip::kCounting, SleepRig::Chip::kMissing}) {
    open_vault(k);
    SleepRig r(k, c, 29500U);
    r.event_with_timer = true;
    SleepReport rep;
    while (!rep.slept) rep = r.loop_once();
    CHECK(rep.woke_by == WakeSource::kButtonUp);
    knd::hal::PinId btn{};
    CHECK(knd::stm32::wake_button(rep.woke_by, btn));
    CHECK(btn == knd::board::kBtnUp);
    CHECK(!k.session.unlocked());
    CHECK(!r.timer_on);
    k.a().on_button(Btn::kUp, k.now);
    CHECK(k.a().display_on());
    CHECK(k.view() == View::kLocked);
  }
}

void a_wait_that_ends_while_going_to_sleep(sim::KeyRig& k) {
  // The timer runs out before the core stops (a slow display). stop2() comes
  // straight back, and the time awake is not counted twice.
  open_vault(k);
  SleepRig r(k, SleepRig::Chip::kStopsInSleep);
  while (k.a().display_on()) {
    r.awake(1U);
    k.a().tick(k.now);
  }
  r.awake(App::kAutoLockMs - App::kDisplayOffMs - 20U);  // awake all the time: 20 ms left
  r.suspend_ms = 100U;
  const std::uint32_t before = k.now;
  const SleepReport rep = knd::stm32::sleep_once(k.a(), r);
  CHECK(rep.slept && rep.woke_by == WakeSource::kTimer);
  CHECK_EQ(k.now - before, 8U + 100U + 50U);
  CHECK(!k.session.unlocked());
  r.leave_alone();
  check_end_state(r);
}

void a_lock_that_is_due_now_comes_before_the_sleep(sim::KeyRig& k) {
  open_vault(k);
  SleepRig r(k, SleepRig::Chip::kCounting);
  k.advance(App::kAutoLockMs - 1000U, 500U);
  k.now += 1500U;  // the clock moved on after the last tick()
  CHECK_EQ(k.a().ms_until_lock(k.now), 0U);
  const SleepReport rep = knd::stm32::sleep_once(k.a(), r);
  CHECK(!rep.slept);
  CHECK_EQ(r.sleeps, 0);
  r.leave_alone();
  check_end_state(r);
  CHECK_EQ(r.timer_starts, 0);
}

void a_locked_key_sleeps_without_a_timer(sim::KeyRig& k) {
  k.press(Btn::kUp);  // display on, nothing else
  SleepRig r(k, SleepRig::Chip::kCounting);
  r.leave_alone();
  check_end_state(r);
  CHECK_EQ(r.timer_starts, 0);
  CHECK_EQ(r.sleeps, 1);
}

// ------------------------------------------------------------------ sleeps with a secret and no session

// A blank Key in the middle of its setup: page 1 of the 24 words.
std::string start_setup_to_the_words(sim::KeyRig& k) {
  if (!k.a().display_on()) k.press(Btn::kUp);
  if (k.view() == View::kMessage) k.press(Btn::kEnter);
  CHECK(k.view() == View::kSetupMenu);
  CHECK(k.pick("NEW VAULT"));
  k.presses(kPin);
  k.presses(kPin);
  CHECK(k.view() == View::kSetupWords);
  return k.scr().lines[0];
}

void check_dropped(SleepRig& r) {
  CHECK(r.for_good);  // back in STOP2 with no timer running and nothing to wake for
  CHECK(!r.timer_on);
  CHECK(!r.k.a().display_on());
  CHECK_EQ(r.k.a().ms_until_lock(r.k.now), App::kNoLockDue);
  CHECK(r.dropped_after_ms() >= static_cast<std::int64_t>(App::kSecretIdleMs) - 1100);
}

void an_unfinished_setup_is_dropped_while_asleep(sim::KeyRig& k) {
  for (const SleepRig::Chip c : {SleepRig::Chip::kCounting, SleepRig::Chip::kMissing, SleepRig::Chip::kStopped,
                                 SleepRig::Chip::kStopsInSleep, SleepRig::Chip::kDiesInSleep}) {
    for (const std::uint32_t lsi : {32000U, 29500U, 34000U}) {
      (void)start_setup_to_the_words(k);
      SleepRig r(k, c, lsi, 499999U);
      r.leave_alone();
      check_dropped(r);
      CHECK(k.shows("SETUP") && k.shows("STOPPED"));
      CHECK(!k.store.provisioned());
      // 10 min; without a clock chip the timer's lower bound counts, which
      // makes them up to 1.5 min longer. The timer reaches 262 s at most, so
      // it is armed again a few times.
      CHECK(r.dropped_after_ms() <= (c == SleepRig::Chip::kCounting ? 610000 : 690000));
      CHECK(r.timer_wakes >= 3 && r.timer_wakes <= 10);
      CHECK_EQ(r.timer_starts, r.timer_wakes);
    }
  }
}

void a_nap_during_setup_loses_nothing(sim::KeyRig& k) {
  // The display goes off after 30 s while someone writes down the words, and
  // the Key sleeps. The next press shows the same page, clock chip or not.
  for (const SleepRig::Chip c : {SleepRig::Chip::kMissing, SleepRig::Chip::kCounting, SleepRig::Chip::kStopped}) {
    const std::string first = start_setup_to_the_words(k);
    SleepRig r(k, c);
    for (int nap = 0; nap < 5; ++nap) {
      r.event_us = r.true_us() + 100LL * 1000000;
      SleepReport rep;
      while (!rep.slept) rep = r.loop_once();
      CHECK(rep.woke_by == WakeSource::kButtonUp);
      CHECK(!r.timer_on);
      k.a().on_button(Btn::kUp, k.now);  // main(), after the 800 ms hold
      CHECK(k.view() == View::kSetupWords);
      CHECK(first == k.scr().lines[0]);
      CHECK_EQ(k.a().ms_until_lock(k.now), App::kSecretIdleMs);
    }
    r.leave_alone();
    check_dropped(r);
  }
}

void without_a_timer_a_setup_keeps_the_key_awake(sim::KeyRig& k) {
  // No sleep timer: rather than losing the words at 30 s, or sleeping on them
  // for good, the Key stays awake for the 10 min.
  for (const SleepRig::Chip c : {SleepRig::Chip::kCounting, SleepRig::Chip::kMissing}) {
    (void)start_setup_to_the_words(k);
    SleepRig r(k, c);
    r.timer_dead = true;
    r.leave_alone();
    check_dropped(r);
    CHECK(r.dropped_after_ms() <= 601000);
    CHECK_EQ(r.sleeps, 1);  // only once it was dropped
  }
}

void words_and_pins_on_a_locked_key_are_dropped_while_asleep(sim::KeyRig& k) {
  for (const bool words : {false, true}) {
    if (!k.a().display_on()) k.press(Btn::kUp);
    CHECK(k.view() == View::kLocked);
    if (words) {
      k.press(Btn::kBack);
      CHECK(k.pick("24 WORDS"));
      k.press(Btn::kEnter);  // the first letter
      CHECK(k.view() == View::kOverrideWords);
    } else {
      k.presses("UuDdEUDEU");
    }
    SleepRig r(k, SleepRig::Chip::kMissing);
    r.leave_alone();
    check_dropped(r);
    check_end_state(r);
    CHECK(k.shows("__________"));
  }
}

void sleeps_with_a_secret() {
  sim::KeyRig k(26);
  an_unfinished_setup_is_dropped_while_asleep(k);
  a_nap_during_setup_loses_nothing(k);
  without_a_timer_a_setup_keeps_the_key_awake(k);
  k.press(Btn::kUp);
  k.press(Btn::kEnter);
  setup_vault(k);
  k.a().lock();
  words_and_pins_on_a_locked_key_are_dropped_while_asleep(k);
}

void whole_sleeps() {
  sim::KeyRig k(25);
  setup_vault(k);
  k.a().lock();
  left_alone_with_a_clock_chip(k);
  left_alone_with_unsaved_text(k);
  left_alone_without_a_clock_chip(k);
  left_alone_with_a_stopped_or_failing_clock_chip(k);
  without_a_timer_it_locks_before_it_sleeps(k);
  the_session_cap_wakes_it_too(k);
  a_press_in_between_does_not_stop_the_lock(k);
  wakes_by_something_else_do_not_hide_a_stopped_clock(k);
  a_press_together_with_the_timer_is_a_press(k);
  a_wait_that_ends_while_going_to_sleep(k);
  a_lock_that_is_due_now_comes_before_the_sleep(k);
  a_locked_key_sleeps_without_a_timer(k);
}

}  // namespace

int main() {
  timer_ticks_round_up_and_are_clamped();
  timer_is_never_early_at_32_khz_and_its_lower_bound_holds();
  ms_until_lock_names_the_moment_tick_locks();
  ms_until_lock_knows_about_unsaved_text();
  a_dock_transfer_holds_the_lock_back();
  lock_only_touches_an_open_session();
  the_timer_is_a_lower_bound_for_the_time_asleep();
  whole_sleeps();
  sleeps_with_a_secret();
  return check::finish("vault_test_key_sleep");
}
