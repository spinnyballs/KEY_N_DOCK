#pragma once
// Micro Crystal RV-3028-C7 RTC (Key U11 on I2C1, Dock U104 on I2C0, addr 0x52).
//
// Uses the chip's own 32-bit UNIX time counter (registers 0x1B..0x1E), which
// runs independently of the calendar registers, so no date maths is needed.
//
// Backup supply (docs/bringup_plan.md §4.2): from the factory the chip
// has backup switchover DISABLED (BSM = 00) and the trickle charger OFF. The
// firmware must write the EEPROM backup register once:
//   Key  U11: BSM = level switching, TCE = 1, TCR = 3 kOhm (charges C_VB1..4),
//              CLKOUT off (see below)
//   Dock U104: BSM = level switching, TCE = 0 (CR2032 is a primary cell: never
//              charge it), CLKOUT off (pin not connected on the Dock)
// ensure_config() reads the RAM mirrors (refreshed from EEPROM at power-up),
// and writes the EEPROM only when a bit differs, so it is safe at every boot
// and costs no EEPROM wear once set. Bit 7 of 0x37 (EEOffset bit 0, factory
// calibration) is always preserved.
//
// CLKOUT (Key: wired to STM32 PC14 for an optional LSE in bypass mode): the
// factory setting is ON at 32.768 kHz, which costs about 1.6 uA in sleep. No
// Key image uses the LSE, so the Key config turns it off (the pin then stays
// LOW). set_clkout(true) switches it back on for as long as it is needed
// (bring-up R2) without touching the EEPROM.
//
// UNTESTED ON SILICON (#6 R1). Register map: RV-3028-C7 Application Manual.

#include <cstdint>

#include "knd/drivers/bus.hpp"

namespace knd::drv {

class Rv3028 {
 public:
  static constexpr std::uint8_t kAddr = 0x52U;

  // Registers.
  static constexpr std::uint8_t kRegTimer0 = 0x0AU;  // countdown value, low 8 bits; 0x0B: high 4 bits
  static constexpr std::uint8_t kRegStatus = 0x0EU;
  static constexpr std::uint8_t kRegCtrl1 = 0x0FU;
  static constexpr std::uint8_t kRegCtrl2 = 0x10U;
  static constexpr std::uint8_t kRegUnix0 = 0x1BU;  // LSB .. 0x1E MSB
  static constexpr std::uint8_t kRegEeAddr = 0x25U;
  static constexpr std::uint8_t kRegEeData = 0x26U;
  static constexpr std::uint8_t kRegEeCmd = 0x27U;
  static constexpr std::uint8_t kRegId = 0x28U;
  static constexpr std::uint8_t kRegEeClkout = 0x35U;  // RAM mirror of EEPROM 0x35
  static constexpr std::uint8_t kRegEeBackup = 0x37U;  // RAM mirror of EEPROM 0x37

  // Status bits.
  static constexpr std::uint8_t kStatusPorf = 1U << 0;
  static constexpr std::uint8_t kStatusBsf = 1U << 5;
  static constexpr std::uint8_t kStatusEeBusy = 1U << 7;
  static constexpr std::uint8_t kStatusTf = 1U << 3;    // countdown timer ran out
  static constexpr std::uint8_t kCtrl1Eerd = 1U << 3;
  // Periodic countdown timer (Control 1 and Control 2).
  static constexpr std::uint8_t kCtrl1Trpt = 1U << 7;   // 1 = start over at the end, 0 = one shot
  static constexpr std::uint8_t kCtrl1Te = 1U << 2;
  static constexpr std::uint8_t kCtrl1TdMask = 3U;
  static constexpr std::uint8_t kCtrl1Td1Hz = 2U;
  static constexpr std::uint8_t kCtrl2Tie = 1U << 4;    // timer -> INT pin

  // EEPROM backup register (0x37) fields.
  static constexpr std::uint8_t kBackupTce = 1U << 5;
  static constexpr std::uint8_t kBackupFede = 1U << 4;
  static constexpr std::uint8_t kBackupBsmShift = 2U;
  static constexpr std::uint8_t kBackupBsmMask = 3U << 2;
  static constexpr std::uint8_t kBackupTcrMask = 3U;
  static constexpr std::uint8_t kBackupEeOffsetBit0 = 1U << 7;  // factory calibration: never touch
  static constexpr std::uint8_t kBackupBsie = 1U << 6;

  // EEPROM CLKOUT register (0x35) fields.
  static constexpr std::uint8_t kClkoutOe = 1U << 7;
  static constexpr std::uint8_t kClkoutFdMask = 7U;  // 000 = 32.768 kHz

  // EEPROM commands.
  static constexpr std::uint8_t kEeCmdFirst = 0x00U;
  static constexpr std::uint8_t kEeCmdUpdateAll = 0x11U;

  enum class Bsm : std::uint8_t { kDisabled = 0, kDirect = 1, kStandby = 2, kLevel = 3 };
  enum class Tcr : std::uint8_t { k3k = 0, k5k = 1, k9k = 2, k15k = 3 };

  struct Config {
    Bsm bsm;
    bool trickle;   // TCE: must be false on the Dock (CR2032)
    Tcr tcr;
    bool clkout;    // CLKOUT enabled at 32.768 kHz (Key: would feed STM32 PC14)
  };
  static constexpr Config kKeyConfig{Bsm::kLevel, true, Tcr::k3k, false};
  static constexpr Config kDockConfig{Bsm::kLevel, false, Tcr::k3k, false};

  explicit Rv3028(II2c& bus) noexcept : bus_(bus) {}

  [[nodiscard]] bool present() noexcept;

  // Reads the UNIX counter (read until two reads agree, so a carry between
  // byte reads can't give a torn value).
  [[nodiscard]] bool read_unix(std::uint32_t& t) noexcept;
  // Writes the UNIX counter and clears PORF.
  [[nodiscard]] bool set_unix(std::uint32_t t) noexcept;
  // true when the chip lost all power since the last set_unix() (PORF = 1).
  [[nodiscard]] bool power_lost(bool& lost) noexcept;

  // Checks the backup/trickle/CLKOUT EEPROM settings and writes them if
  // needed. `wrote` reports whether an EEPROM write happened.
  [[nodiscard]] bool ensure_config(const Config& cfg, bool& wrote) noexcept;

  // Switches CLKOUT (32.768 kHz) on or off in the configuration RAM only, so
  // it takes effect at once and costs no EEPROM write. The chip reloads the
  // RAM from EEPROM at power-up and once a day at 00:00, which puts CLKOUT
  // back to what ensure_config() stored.
  [[nodiscard]] bool set_clkout(bool on) noexcept;

  // Wake timer ("clock alarm", bring-up 3.6): the periodic countdown timer at
  // 1 Hz, as a one-shot. `seconds` after the start the chip pulls INT LOW for
  // about 7.8 ms and lets go by itself; TF stays set until the next start or
  // stop. The first second can be a little short (the count is not lined up
  // with the write). Only the timer bits are touched: PORF, the other flags
  // and the other settings stay as they are. Not stored in the EEPROM.
  // INT is open-drain and needs a pull-up; on the v2 carrier it is not wired
  // to anything (see board::kRtcIntN).
  static constexpr std::uint32_t kWakeTimerMaxS = 4095U;  // 12 bits
  [[nodiscard]] bool wake_timer_start(std::uint32_t seconds) noexcept;
  [[nodiscard]] bool wake_timer_stop() noexcept;
  [[nodiscard]] bool wake_timer_fired(bool& fired) noexcept;

  // Pure helpers (unit-tested): new register values for a config.
  static std::uint8_t backup_value(std::uint8_t current, const Config& cfg) noexcept;
  static std::uint8_t clkout_value(std::uint8_t current, const Config& cfg) noexcept;

 private:
  [[nodiscard]] bool wait_eeprom() noexcept;
  [[nodiscard]] bool reg(std::uint8_t r, std::uint8_t& v) noexcept { return bus_.read_reg(kAddr, r, &v, 1U); }
  [[nodiscard]] bool set(std::uint8_t r, std::uint8_t v) noexcept { return bus_.write_reg8(kAddr, r, v); }

  II2c& bus_;
};

}  // namespace knd::drv
