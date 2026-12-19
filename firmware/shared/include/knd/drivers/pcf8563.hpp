#pragma once
// NXP PCF8563 RTC (I2C addr 0x51) on the small adapter board that stands in
// for the RV-3028-C7 while that chip can't be bought (Key U11, Dock U104 on
// the modular carrier; hardware/dev_board_mod/exports/rtc_adapter).
//
// The chip keeps a BCD calendar (registers 0x02..0x08), not a UNIX counter,
// so this driver converts. It covers 2000-01-01 .. 2099-12-31.
//
// What is different from the RV-3028, and how the driver deals with it:
//  - No EEPROM. Every setting is lost with the supply, so ensure_config()
//    checks the control registers at every boot and writes them when they
//    differ: CLKOUT off (it is ON at 32.768 kHz after power-up), timer and
//    alarms off, no interrupts, test bits cleared.
//  - No backup pin and no charger. The adapter board does that with two
//    diodes and the SJ1 link, so there is nothing to set here and the same
//    settings are right for the Key and the Dock.
//  - "Power was lost" is the VL flag (bit 7 of the seconds register), which
//    the chip sets at power-up and when its supply drops below about 0.9 V.
//    After that the calendar holds nothing useful. ensure_config() then
//    restarts the calendar at 2000-01-01 with the century bit SET. This
//    driver uses that bit as its "time not set" mark: power_lost() stays true
//    until set_unix() writes a real time, exactly like the RV-3028's PORF,
//    while read_unix() already counts seconds again (the Key measures its
//    time asleep with it before the Dock has set the clock).
//  - While VL is set, read_unix() fails. A chip that lost its supply while
//    the MCU stayed up is not trusted until the next ensure_config().
//  - All seven time registers are read in ONE transfer. The chip holds its
//    counters still during a transfer, so the value can't be torn.
//
// Accuracy comes from the crystal on the adapter (about 20 ppm, a minute or
// two a month). The chip has no offset register to trim it.
//
// UNTESTED ON SILICON. Register map: NXP PCF8563 data sheet Rev. 11.

#include <cstddef>
#include <cstdint>

#include "knd/drivers/bus.hpp"

namespace knd::drv {

class Pcf8563 {
 public:
  static constexpr std::uint8_t kAddr = 0x51U;

  // Registers.
  static constexpr std::uint8_t kRegCtrl1 = 0x00U;
  static constexpr std::uint8_t kRegCtrl2 = 0x01U;
  static constexpr std::uint8_t kRegSeconds = 0x02U;      // VL_seconds .. 0x08 years
  static constexpr std::uint8_t kRegMinuteAlarm = 0x09U;  // .. 0x0C weekday alarm
  static constexpr std::uint8_t kRegClkout = 0x0DU;
  static constexpr std::uint8_t kRegTimerCtrl = 0x0EU;
  static constexpr std::uint8_t kRegTimer = 0x0FU;        // countdown value

  // Control_status_1: TEST1, STOP and TESTC must all be 0 in normal use
  // (TESTC is 1 after power-up).
  static constexpr std::uint8_t kCtrl1Test1 = 1U << 7;
  static constexpr std::uint8_t kCtrl1Stop = 1U << 5;
  static constexpr std::uint8_t kCtrl1TestC = 1U << 3;
  static constexpr std::uint8_t kCtrl1Used = kCtrl1Test1 | kCtrl1Stop | kCtrl1TestC;
  // Control_status_2: TI_TP, AF, TF, AIE, TIE.
  static constexpr std::uint8_t kCtrl2Used = 0x1FU;
  static constexpr std::uint8_t kCtrl2Af = 1U << 3;        // flags: write 0 to clear, 1 leaves them
  static constexpr std::uint8_t kCtrl2Tf = 1U << 2;
  static constexpr std::uint8_t kCtrl2Aie = 1U << 1;
  static constexpr std::uint8_t kCtrl2Tie = 1U << 0;       // timer -> INT pin, LOW while TF is set

  static constexpr std::uint8_t kSecondsVl = 1U << 7;      // supply was too low: time not valid
  static constexpr std::uint8_t kMonthsNotSet = 1U << 7;   // century bit, used as "time not set"
  static constexpr std::uint8_t kAlarmOff = 1U << 7;       // AE = 1: this alarm field is off
  static constexpr std::uint8_t kClkoutFe = 1U << 7;       // CLKOUT enabled
  static constexpr std::uint8_t kClkoutFdMask = 3U;        // 00 = 32.768 kHz
  static constexpr std::uint8_t kTimerTe = 1U << 7;
  static constexpr std::uint8_t kTimerTdMask = 3U;
  static constexpr std::uint8_t kTimerOff = 3U;            // TE = 0, source 1/60 Hz (lowest current)
  static constexpr std::uint8_t kTimer1Hz = 2U;

  static constexpr std::size_t kTimeRegs = 7U;             // seconds .. years
  static constexpr std::uint32_t kUnixMin = 946684800U;    // 2000-01-01 00:00:00 UTC
  static constexpr std::uint32_t kUnixMax = 4102444799U;   // 2099-12-31 23:59:59 UTC

  explicit Pcf8563(II2c& bus) noexcept : bus_(bus) {}

  // The chip has no ID register: present() is an answer at 0x51.
  [[nodiscard]] bool present() noexcept;

  // UNIX seconds from the calendar. Fails on a bus error, while VL is set,
  // and when the registers don't hold a valid date.
  [[nodiscard]] bool read_unix(std::uint32_t& t) noexcept;
  // Writes the calendar, clears VL and the "time not set" mark, and reads the
  // time back. Fails outside kUnixMin..kUnixMax without touching the chip.
  [[nodiscard]] bool set_unix(std::uint32_t t) noexcept;
  // true when the chip lost its supply since the last set_unix().
  [[nodiscard]] bool power_lost(bool& lost) noexcept;

  // Run at every boot: puts the control registers right and, after a power
  // loss, restarts the calendar (see the top of this file). `wrote` reports
  // whether anything had to be written.
  [[nodiscard]] bool ensure_config(bool& wrote) noexcept;

  // CLKOUT at 32.768 kHz on or off, until the next ensure_config(). The pin
  // is open-drain and goes nowhere on the adapter but to a test pad (it needs
  // R2 fitted there): it is for measuring the crystal, nothing else.
  [[nodiscard]] bool set_clkout(bool on) noexcept;

  // Wake timer ("clock alarm", bring-up 3.6): the countdown timer at 1 Hz.
  // `seconds` after the start the chip pulls INT LOW and HOLDS it there until
  // wake_timer_stop() or the next start (the RV-3028 only pulses it). The
  // first second can be a little short. ensure_config() at the next boot
  // switches a running timer off, like every other setting it does not want.
  // INT (pin 3) is open-drain and needs a pull-up; it goes to no pad of the
  // adapter board, so it takes a wire on the chip's own pin.
  static constexpr std::uint32_t kWakeTimerMaxS = 255U;  // 8 bits
  [[nodiscard]] bool wake_timer_start(std::uint32_t seconds) noexcept;
  [[nodiscard]] bool wake_timer_stop() noexcept;
  [[nodiscard]] bool wake_timer_fired(bool& fired) noexcept;

  // Pure helpers (unit-tested). `regs` are the seven registers from
  // kRegSeconds on. decode() ignores VL, the century bit and the unused bits;
  // encode() writes them as 0 and fills in the weekday (0 = Sunday).
  [[nodiscard]] static bool decode(const std::uint8_t regs[kTimeRegs], std::uint32_t& t) noexcept;
  [[nodiscard]] static bool encode(std::uint32_t t, std::uint8_t regs[kTimeRegs]) noexcept;

 private:
  [[nodiscard]] bool restart_calendar() noexcept;

  II2c& bus_;
};

}  // namespace knd::drv
