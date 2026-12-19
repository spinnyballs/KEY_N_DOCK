#include "knd/drivers/rv3028.hpp"

namespace knd::drv {

bool II2c::write_reg(std::uint8_t addr, std::uint8_t r, const std::uint8_t* data, std::size_t len) noexcept {
  constexpr std::size_t kMax = 129U;  // SSD1306: control byte + one 128-column row
  std::uint8_t buf[kMax];
  if (len + 1U > kMax) return false;
  buf[0] = r;
  for (std::size_t i = 0; i < len; ++i) buf[i + 1U] = data[i];
  return write(addr, buf, len + 1U);
}

bool Rv3028::present() noexcept {
  std::uint8_t id = 0;
  // ID register: HID (upper nibble) = 3 for the RV-3028.
  return reg(kRegId, id) && (id >> 4) == 3U;
}

bool Rv3028::read_unix(std::uint32_t& t) noexcept {
  for (int tries = 0; tries < 4; ++tries) {
    std::uint8_t a[4] = {}, b[4] = {};
    if (!bus_.read_reg(kAddr, kRegUnix0, a, 4U) || !bus_.read_reg(kAddr, kRegUnix0, b, 4U)) return false;
    bool same = true;
    for (int i = 0; i < 4; ++i) same = same && a[i] == b[i];
    if (same) {
      t = static_cast<std::uint32_t>(a[0]) | (static_cast<std::uint32_t>(a[1]) << 8) |
          (static_cast<std::uint32_t>(a[2]) << 16) | (static_cast<std::uint32_t>(a[3]) << 24);
      return true;
    }
  }
  return false;
}

bool Rv3028::set_unix(std::uint32_t t) noexcept {
  const std::uint8_t v[4] = {static_cast<std::uint8_t>(t), static_cast<std::uint8_t>(t >> 8),
                             static_cast<std::uint8_t>(t >> 16), static_cast<std::uint8_t>(t >> 24)};
  if (!bus_.write_reg(kAddr, kRegUnix0, v, 4U)) return false;
  std::uint8_t st = 0;
  if (!reg(kRegStatus, st)) return false;
  // Clear PORF and BSF; keep EEbusy (read-only) and the other flags as they were.
  if (!set(kRegStatus, static_cast<std::uint8_t>(st & ~(kStatusPorf | kStatusBsf | kStatusEeBusy)))) return false;
  std::uint32_t back = 0;
  return read_unix(back) && back - t <= 2U;
}

bool Rv3028::power_lost(bool& lost) noexcept {
  std::uint8_t st = 0;
  if (!reg(kRegStatus, st)) return false;
  lost = (st & kStatusPorf) != 0U;
  return true;
}

std::uint8_t Rv3028::backup_value(std::uint8_t cur, const Config& cfg) noexcept {
  std::uint8_t v = static_cast<std::uint8_t>(cur & (kBackupEeOffsetBit0 | kBackupBsie));
  v = static_cast<std::uint8_t>(v | (static_cast<std::uint8_t>(cfg.bsm) << kBackupBsmShift));
  // Fast edge detection is recommended with switchover enabled (App Manual).
  if (cfg.bsm != Bsm::kDisabled) v = static_cast<std::uint8_t>(v | kBackupFede);
  if (cfg.trickle) v = static_cast<std::uint8_t>(v | kBackupTce);
  v = static_cast<std::uint8_t>(v | (static_cast<std::uint8_t>(cfg.tcr) & kBackupTcrMask));
  return v;
}

std::uint8_t Rv3028::clkout_value(std::uint8_t cur, const Config& cfg) noexcept {
  std::uint8_t v = static_cast<std::uint8_t>(cur & ~(kClkoutOe | kClkoutFdMask));
  if (cfg.clkout) v = static_cast<std::uint8_t>(v | kClkoutOe);  // FD = 000: 32.768 kHz
  return v;
}

bool Rv3028::set_clkout(bool on) noexcept {
  std::uint8_t cur = 0;
  if (!reg(kRegEeClkout, cur)) return false;
  const Config cfg{Bsm::kDisabled, false, Tcr::k3k, on};  // only .clkout is used
  return set(kRegEeClkout, clkout_value(cur, cfg));
}

// Application Manual, "Use of the Periodic Countdown Timer Interrupt": TE,
// TIE and TF to 0 first; then the mode and the value; then TIE; TE last.
bool Rv3028::wake_timer_stop() noexcept {
  std::uint8_t c1 = 0, c2 = 0, st = 0;
  if (!reg(kRegCtrl1, c1) || !set(kRegCtrl1, static_cast<std::uint8_t>(c1 & ~kCtrl1Te))) return false;
  if (!reg(kRegCtrl2, c2) || !set(kRegCtrl2, static_cast<std::uint8_t>(c2 & ~kCtrl2Tie))) return false;
  // Clear TF only; the other flags go back as they were read (PORF included).
  if (!reg(kRegStatus, st)) return false;
  return set(kRegStatus, static_cast<std::uint8_t>(st & ~(kStatusTf | kStatusEeBusy)));
}

bool Rv3028::wake_timer_start(std::uint32_t seconds) noexcept {
  if (seconds == 0U || seconds > kWakeTimerMaxS) return false;
  if (!wake_timer_stop()) return false;
  std::uint8_t c1 = 0, c2 = 0;
  if (!reg(kRegCtrl1, c1)) return false;
  c1 = static_cast<std::uint8_t>((c1 & ~(kCtrl1Trpt | kCtrl1Te | kCtrl1TdMask)) | kCtrl1Td1Hz);  // one shot, 1 Hz
  const std::uint8_t value[2] = {static_cast<std::uint8_t>(seconds), static_cast<std::uint8_t>(seconds >> 8)};
  if (!set(kRegCtrl1, c1) || !bus_.write_reg(kAddr, kRegTimer0, value, sizeof(value))) return false;
  if (!reg(kRegCtrl2, c2) || !set(kRegCtrl2, static_cast<std::uint8_t>(c2 | kCtrl2Tie))) return false;
  return set(kRegCtrl1, static_cast<std::uint8_t>(c1 | kCtrl1Te));
}

bool Rv3028::wake_timer_fired(bool& fired) noexcept {
  std::uint8_t st = 0;
  if (!reg(kRegStatus, st)) return false;
  fired = (st & kStatusTf) != 0U;
  return true;
}

bool Rv3028::wait_eeprom() noexcept {
  for (int i = 0; i < 100; ++i) {  // EEPROM update takes ~ 10 ms per byte, < 100 ms total
    std::uint8_t st = 0;
    if (!reg(kRegStatus, st)) return false;
    if ((st & kStatusEeBusy) == 0U) return true;
    bus_.delay_us(2000U);
  }
  return false;
}

bool Rv3028::ensure_config(const Config& cfg, bool& wrote) noexcept {
  wrote = false;
  std::uint8_t backup = 0, clkout = 0;
  if (!wait_eeprom() || !reg(kRegEeBackup, backup) || !reg(kRegEeClkout, clkout)) return false;
  const std::uint8_t want_backup = backup_value(backup, cfg);
  const std::uint8_t want_clkout = clkout_value(clkout, cfg);
  if (want_backup == backup && want_clkout == clkout) return true;

  // App Manual EEPROM write: disable auto refresh (EERD = 1), write the RAM
  // mirrors, "update all" (0x00 then 0x11), wait for EEbusy, re-enable refresh.
  std::uint8_t ctrl1 = 0;
  if (!reg(kRegCtrl1, ctrl1)) return false;
  if (!set(kRegCtrl1, static_cast<std::uint8_t>(ctrl1 | kCtrl1Eerd))) return false;
  bool ok = set(kRegEeBackup, want_backup) && set(kRegEeClkout, want_clkout) &&
            set(kRegEeCmd, kEeCmdFirst) && set(kRegEeCmd, kEeCmdUpdateAll) && wait_eeprom();
  ok = set(kRegCtrl1, static_cast<std::uint8_t>(ctrl1 & ~kCtrl1Eerd)) && ok;
  wrote = ok;
  if (!ok) return false;
  // Read back the mirrors.
  std::uint8_t b2 = 0, c2 = 0;
  return reg(kRegEeBackup, b2) && reg(kRegEeClkout, c2) && b2 == want_backup && c2 == want_clkout;
}

}  // namespace knd::drv
