// Host tests for what wakes the Key from STOP2 (bring-up 3.6).
//   Every button wakes it: Up PA0, Enter PA1 and Down PA4 (Roshan,
//   2026-12-19). The Hall sensor PA7 and USB PA5 wake it on both edges.
//   The clock chip's INT pin on PC13 ("clock alarm") can wake it too, but
//   that is switched off (board::kRtcAlarmWake) until a clock is fitted and
//   its INT pin is wired to PC13.
//   The STM32's own timer (LPTIM1) wakes it when an open vault is due to
//   lock; that sequence is in test_key_sleep.cpp.
// These check the tables and helpers that stm32::enter_stop2() and the main
// loops are built from. The register writes themselves are only proven on
// the chip (bring-up 3.6).

#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "check.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "stm32l431_hal.hpp"

namespace {
namespace board = knd::board;
using knd::hal::PinId;
using knd::stm32::WakeSource;

std::uint32_t line(PinId p) { return 1U << p.pin; }

void every_button_wakes_the_key() {
  for (const PinId btn : {board::kBtnUp, board::kBtnSel, board::kBtnDn}) {
    CHECK((board::kStop2WakeFalling & line(btn)) != 0U);  // a press pulls the pin LOW
    CHECK((board::kStop2WakeRising & line(btn)) == 0U);   // letting go must not wake it
  }
}

void hall_and_usb_wake_on_both_edges() {
  for (const PinId pin : {board::kHallDockN, board::kVbusSense}) {
    CHECK((board::kStop2WakeFalling & line(pin)) != 0U);
    CHECK((board::kStop2WakeRising & line(pin)) != 0U);
  }
}

void nothing_else_wakes_the_key() {
  const std::uint32_t known = line(board::kBtnUp) | line(board::kBtnSel) | line(board::kBtnDn) |
                              line(board::kHallDockN) | line(board::kVbusSense);
  CHECK_EQ(board::kStop2WakeFalling & ~known, 0U);
  CHECK_EQ(board::kStop2WakeRising & ~known, 0U);
}

// After a button wake that button has to stay down for hw::kWakeHoldMs
// (pocket wake rule), so the main loop must know which one it was.
void a_button_wake_names_the_button_to_hold() {
  PinId btn{knd::hal::Port::B, 15};
  CHECK(knd::stm32::wake_button(WakeSource::kButtonUp, btn));
  CHECK(btn == board::kBtnUp);
  CHECK(knd::stm32::wake_button(WakeSource::kButtonSelect, btn));
  CHECK(btn == board::kBtnSel);
  CHECK(knd::stm32::wake_button(WakeSource::kButtonDown, btn));
  CHECK(btn == board::kBtnDn);
}

void other_wakes_need_no_hold() {
  for (const WakeSource w : {WakeSource::kNone, WakeSource::kHall, WakeSource::kVbus, WakeSource::kRtcAlarm,
                             WakeSource::kTimer}) {
    PinId btn{knd::hal::Port::B, 15};
    CHECK(!knd::stm32::wake_button(w, btn));
    CHECK((btn == PinId{knd::hal::Port::B, 15}));  // left alone
  }
}

// The bring-up shell prints these after `stop2`.
void wake_sources_have_names() {
  CHECK(std::strcmp(knd::stm32::wake_source_name(WakeSource::kNone), "none") == 0);
  CHECK(std::strcmp(knd::stm32::wake_source_name(WakeSource::kButtonUp), "Up") == 0);
  CHECK(std::strcmp(knd::stm32::wake_source_name(WakeSource::kButtonSelect), "Enter") == 0);
  CHECK(std::strcmp(knd::stm32::wake_source_name(WakeSource::kButtonDown), "Down") == 0);
  CHECK(std::strcmp(knd::stm32::wake_source_name(WakeSource::kHall), "Hall") == 0);
  CHECK(std::strcmp(knd::stm32::wake_source_name(WakeSource::kVbus), "VBUS") == 0);
  CHECK(std::strcmp(knd::stm32::wake_source_name(WakeSource::kRtcAlarm), "RTC alarm") == 0);
  CHECK(std::strcmp(knd::stm32::wake_source_name(WakeSource::kTimer), "timer") == 0);
}

// Several sources can be pending at one wake; their interrupts then run in
// the order of their numbers, the timer's last. The report must not depend
// on that order: a button always wins, the timer never hides anything.
void the_strongest_wake_source_is_reported() {
  using knd::stm32::stronger_wake;
  const WakeSource order[] = {WakeSource::kNone, WakeSource::kTimer, WakeSource::kRtcAlarm, WakeSource::kVbus,
                              WakeSource::kHall};
  for (std::size_t i = 0; i < 5U; ++i) {
    for (std::size_t j = 0; j < 5U; ++j) {
      CHECK(stronger_wake(order[i], order[j]) == order[i > j ? i : j]);
    }
    for (const WakeSource b : {WakeSource::kButtonUp, WakeSource::kButtonSelect, WakeSource::kButtonDown}) {
      CHECK(stronger_wake(order[i], b) == b);
      CHECK(stronger_wake(b, order[i]) == b);
    }
  }
  // Two buttons: the first one stays, so that one press names one button.
  CHECK(stronger_wake(WakeSource::kButtonDown, WakeSource::kButtonUp) == WakeSource::kButtonDown);
}

// A press or the Dock's magnet between the main loop's last look at the pins
// and the moment the wake lines listen gives no edge any more. enter_stop2()
// then looks at the levels and does not sleep.
void a_change_just_before_the_sleep_is_not_missed() {
  using knd::stm32::missed_wake;
  // up, select, down pressed; Hall LOW; what the caller last saw of the Hall pin
  CHECK(missed_wake(false, false, false, false, false) == WakeSource::kNone);
  CHECK(missed_wake(false, false, false, true, true) == WakeSource::kNone);  // stop2 of the bring-up shell, docked
  CHECK(missed_wake(true, false, false, false, false) == WakeSource::kButtonUp);
  CHECK(missed_wake(false, true, false, false, false) == WakeSource::kButtonSelect);
  CHECK(missed_wake(false, false, true, false, false) == WakeSource::kButtonDown);
  CHECK(missed_wake(false, false, false, true, false) == WakeSource::kHall);
  CHECK(missed_wake(false, false, false, false, true) == WakeSource::kHall);
  CHECK(missed_wake(false, false, true, true, false) == WakeSource::kButtonDown);  // the button wins
}

void the_clock_alarm_wake_is_switched_off() {
  CHECK(!board::kRtcAlarmWake);
  CHECK_EQ(board::stop2_wake_falling(false), board::kStop2WakeFalling);
  CHECK_EQ(board::stop2_wake_falling(board::kRtcAlarmWake), board::kStop2WakeFalling);
}

void switched_on_the_clock_alarm_wakes_when_int_goes_low() {
  // PC13: not used by the carrier, on pin 1 of the STM32 board's left header,
  // and one of the chip's WKUP pins (WKUP2).
  CHECK((board::kRtcIntN == PinId{knd::hal::Port::C, 13}));
  // Its EXTI line is not shared with another wake pin (lines go by pin
  // number, whatever the port).
  CHECK_EQ(line(board::kRtcIntN) & (board::kStop2WakeFalling | board::kStop2WakeRising), 0U);
  CHECK_EQ(board::stop2_wake_falling(true), board::kStop2WakeFalling | line(board::kRtcIntN));
}

}  // namespace

int main() {
  every_button_wakes_the_key();
  hall_and_usb_wake_on_both_edges();
  nothing_else_wakes_the_key();
  a_button_wake_names_the_button_to_hold();
  other_wakes_need_no_hold();
  wake_sources_have_names();
  the_strongest_wake_source_is_reported();
  a_change_just_before_the_sleep_is_not_missed();
  the_clock_alarm_wake_is_switched_off();
  switched_on_the_clock_alarm_wakes_when_int_goes_low();
  return check::finish("vault_test_key_wake");
}
