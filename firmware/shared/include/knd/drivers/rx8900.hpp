#pragma once
// Epson RX8900CE RTC (I2C addr 0x32): the clock of the final Key, one of the
// two options on the final Dock, and the chip on the adapter board that goes
// onto the empty RV-3028 pads of the modular carrier (Key U11, Dock U104;
// hardware/dev_board_mod/exports/rtc_adapter).
//
// The crystal is inside and temperature compensated (UB grade: +-3.8 ppm at
// 0..50 C, +-5 ppm at -40..85 C). The chip keeps a BCD calendar (registers
// 0x00..0x06), not a UNIX counter, so this driver converts. It covers
// 2000-01-01 .. 2099-12-31.
//
// What is different from the RV-3028, and how the driver deals with it:
//  - No EEPROM. Every setting is lost with the supply, so ensure_config()
//    checks the control registers at every boot and writes them when they
//    differ.
//  - "Power was lost" is the VLF flag, which the chip sets at power-up and
//    when its supply drops below 1.6 V. After that the calendar holds nothing
//    useful. ensure_config() then restarts it at 2000-01-01, so that
//    read_unix() counts seconds again (the Key measures its time asleep with
//    it before the Dock has set the clock), while power_lost() stays true
//    until set_unix() writes a real time, like the RV-3028's PORF.
//  - That "not set yet" state is kept in the chip's one free RAM byte (0x07):
//    kMarkNotSet or kMarkSet. Any other value means that this driver never
//    set the chip up, whatever VLF says. That matters because a supply that
//    rises too fast or too slowly may not reset the chip at all.
//  - While VLF is set, read_unix() fails. A chip that lost its supply while
//    the MCU stayed up is not trusted until the next ensure_config().
//  - Time, mark and flags are read in ONE transfer. The chip holds its
//    counters still during a transfer, so the value can't be torn. (It drops
//    a transfer that takes longer than 0.95 s.)
//  - Chips of this family now and then don't answer for about 61 us, so
//    every transfer is tried up to three times.
//  - After the supply comes on, the oscillator needs up to 1 s at 25 C (3 s
//    at worst), and VLF can't be cleared before it runs. Until then
//    ensure_config() fails; drv::RtcChip calls it again.
//
// Backup supply: the chip can switch between VDD and VBAT by itself, but it
// looks at VDD only once a second. In between, its switch joins the two pins,
// so a backup on VBAT can empty into a supply that goes away quickly. The
// boards therefore do it with two diodes outside the chip, VDD and VBAT both
// sit behind them, and the detector is switched off (kKeyBackup, kDockBackup).
//
// UNTESTED ON SILICON. Register map: Epson application manual ETM45E-11.

#include <cstddef>
#include <cstdint>

#include "knd/drivers/bus.hpp"

namespace knd::drv {

class Rx8900 {
 public:
  static constexpr std::uint8_t kAddr = 0x32U;

  // Registers.
  static constexpr std::uint8_t kRegSeconds = 0x00U;    // .. 0x06 years
  static constexpr std::uint8_t kRegMark = 0x07U;       // RAM, free for any use
  static constexpr std::uint8_t kRegTimer = 0x0BU;      // countdown preset, 12 bits, low byte first
  static constexpr std::uint8_t kRegExtension = 0x0DU;
  static constexpr std::uint8_t kRegFlag = 0x0EU;
  static constexpr std::uint8_t kRegControl = 0x0FU;
  static constexpr std::uint8_t kRegTemp = 0x17U;       // see celsius()
  static constexpr std::uint8_t kRegBackup = 0x18U;

  static constexpr std::uint8_t kExtTest = 1U << 7;     // must always be 0
  static constexpr std::uint8_t kExtTe = 1U << 4;       // countdown timer on
  static constexpr std::uint8_t kExtTsel1Hz = 2U;       // timer counts seconds
  static constexpr std::uint8_t kExtIdle = kExtTsel1Hz; // what ensure_config() wants

  static constexpr std::uint8_t kFlagUf = 1U << 5;      // flags: write 0 to clear, 1 leaves them
  static constexpr std::uint8_t kFlagTf = 1U << 4;
  static constexpr std::uint8_t kFlagAf = 1U << 3;
  static constexpr std::uint8_t kFlagVlf = 1U << 1;     // supply was too low: time not valid
  static constexpr std::uint8_t kFlagVdet = 1U << 0;    // was below 1.95 V: temperature compensation paused
  static constexpr std::uint8_t kFlagAll = kFlagUf | kFlagTf | kFlagAf | kFlagVlf | kFlagVdet;

  static constexpr std::uint8_t kCtrlCsel2s = 1U << 6;  // compensate every 2 s (the default)
  static constexpr std::uint8_t kCtrlTie = 1U << 4;     // timer -> INT pin
  static constexpr std::uint8_t kCtrlReset = 1U << 0;   // starts the second over, clears itself
  static constexpr std::uint8_t kCtrlUsed = 0xF9U;
  static constexpr std::uint8_t kCtrlIdle = kCtrlCsel2s;

  static constexpr std::uint8_t kBackupVdetOff = 1U << 3;  // supply detector off
  static constexpr std::uint8_t kBackupSwOff = 1U << 2;    // with the detector off: switch open
  static constexpr std::uint8_t kBackupUsed = 0x0FU;
  // Both boards tie VDD and VBAT together behind the diodes, where the switch
  // makes no difference. The Key leaves it closed, as Epson's example does.
  // The Dock opens it, so that the chip never has a path of its own to the
  // CR2032, which must not be charged.
  static constexpr std::uint8_t kKeyBackup = kBackupVdetOff;
  static constexpr std::uint8_t kDockBackup = kBackupVdetOff | kBackupSwOff;

  static constexpr std::uint8_t kMarkSet = 0xA5U;       // set_unix() wrote the time
  static constexpr std::uint8_t kMarkNotSet = 0x5AU;    // calendar restarted, counts from 2000

  static constexpr std::size_t kTimeRegs = 7U;            // seconds .. years
  static constexpr std::uint32_t kUnixMin = 946684800U;   // 2000-01-01 00:00:00 UTC
  static constexpr std::uint32_t kUnixMax = 4102444799U;  // 2099-12-31 23:59:59 UTC

  explicit Rx8900(II2c& bus) noexcept : bus_(bus) {}

  // The chip has no ID register: present() is an answer at 0x32.
  [[nodiscard]] bool present() noexcept;

  // UNIX seconds from the calendar. Fails on a bus error, while VLF is set,
  // on a chip that was never set up, and when the registers hold no date.
  [[nodiscard]] bool read_unix(std::uint32_t& t) noexcept;
  // Writes the calendar (the new second starts now), clears VLF, VDET and the
  // "not set yet" mark, and reads the time back. Fails outside
  // kUnixMin..kUnixMax without touching the chip.
  [[nodiscard]] bool set_unix(std::uint32_t t) noexcept;
  // true when the chip lost its supply since the last set_unix().
  [[nodiscard]] bool power_lost(bool& lost) noexcept;

  // Run at every boot: puts the control registers right and, after a power
  // loss, restarts the calendar (see the top of this file). `backup` is
  // kKeyBackup or kDockBackup. `wrote` reports whether anything was written.
  [[nodiscard]] bool ensure_config(std::uint8_t backup, bool& wrote) noexcept;

  // Wake timer ("clock alarm", bring-up 3.6): the countdown timer at 1 Hz.
  // `seconds` after the start the chip pulls INT LOW for 7.8 ms, and again
  // every `seconds` until wake_timer_stop(). The first count can be up to a
  // second short. ensure_config() at the next boot switches a running timer
  // off. INT (pin 10) is open-drain and needs a pull-up.
  static constexpr std::uint32_t kWakeTimerMaxS = 4095U;  // 12 bits
  [[nodiscard]] bool wake_timer_start(std::uint32_t seconds) noexcept;
  [[nodiscard]] bool wake_timer_stop() noexcept;
  [[nodiscard]] bool wake_timer_fired(bool& fired) noexcept;

  // Pure helpers (unit-tested). `regs` are the seven registers from
  // kRegSeconds on. decode() does not look at the weekday; encode() fills it
  // in (one bit: Sunday 0x01 .. Saturday 0x40).
  [[nodiscard]] static bool decode(const std::uint8_t regs[kTimeRegs], std::uint32_t& t) noexcept;
  [[nodiscard]] static bool encode(std::uint32_t t, std::uint8_t regs[kTimeRegs]) noexcept;
  // kRegTemp in whole degrees, within 5 C. The chip measures it for its own
  // compensation; a bring-up shell shows it as a sign that this works.
  [[nodiscard]] static int celsius(std::uint8_t raw) noexcept;

 private:
  static constexpr std::size_t kSnapshotRegs = kRegFlag + 1U;  // time, mark, flags and what lies between

  [[nodiscard]] bool read(std::uint8_t reg, std::uint8_t* out, std::size_t len) noexcept;
  [[nodiscard]] bool write(std::uint8_t reg, const std::uint8_t* data, std::size_t len) noexcept;
  [[nodiscard]] bool write_time(std::uint32_t t, std::uint8_t mark) noexcept;
  [[nodiscard]] static bool valid_time(const std::uint8_t snapshot[kSnapshotRegs], std::uint32_t& t) noexcept;

  II2c& bus_;
};

}  // namespace knd::drv
