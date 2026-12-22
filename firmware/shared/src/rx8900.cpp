#include "knd/drivers/rx8900.hpp"

namespace knd::drv {

namespace {

constexpr std::uint32_t kDaySeconds = 86400U;
constexpr std::uint32_t kDaysTo2000 = 10957U;  // 1970-01-01 .. 2000-01-01

// 2000..2099 only, where every fourth year is a leap year (2000 is one, and
// 2100, which is not, is outside the chip's range).
constexpr bool leap(unsigned year2) noexcept { return (year2 & 3U) == 0U; }

unsigned days_in_month(unsigned year2, unsigned month) noexcept {
  static constexpr std::uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return month == 2U && leap(year2) ? 29U : kDays[month - 1U];
}

std::uint8_t to_bcd(unsigned v) noexcept { return static_cast<std::uint8_t>(((v / 10U) << 4) | (v % 10U)); }

bool from_bcd(std::uint8_t v, unsigned& out) noexcept {
  if ((v & 0x0FU) > 9U || (v >> 4) > 9U) return false;
  out = (v >> 4) * 10U + (v & 0x0FU);
  return true;
}

constexpr int kTries = 3;
constexpr std::uint32_t kRetryUs = 40U;  // three tries reach past the 61 us without an answer

}  // namespace

bool Rx8900::decode(const std::uint8_t regs[kTimeRegs], std::uint32_t& t) noexcept {
  unsigned sec = 0, min = 0, hour = 0, day = 0, month = 0, year = 0;
  if (!from_bcd(regs[0], sec) || !from_bcd(regs[1], min) || !from_bcd(regs[2], hour) || !from_bcd(regs[4], day) ||
      !from_bcd(regs[5], month) || !from_bcd(regs[6], year)) {
    return false;
  }
  if (sec > 59U || min > 59U || hour > 23U || month < 1U || month > 12U) return false;
  if (day < 1U || day > days_in_month(year, month)) return false;

  std::uint32_t days = kDaysTo2000 + year * 365U + (year + 3U) / 4U;  // leap days of the years before
  for (unsigned m = 1U; m < month; ++m) days += days_in_month(year, m);
  days += day - 1U;
  t = days * kDaySeconds + hour * 3600U + min * 60U + sec;
  return true;
}

bool Rx8900::encode(std::uint32_t t, std::uint8_t regs[kTimeRegs]) noexcept {
  if (t < kUnixMin || t > kUnixMax) return false;
  const std::uint32_t days_1970 = t / kDaySeconds;
  const std::uint32_t in_day = t % kDaySeconds;
  std::uint32_t days = days_1970 - kDaysTo2000;
  unsigned year = 0U;
  for (;;) {
    const std::uint32_t n = leap(year) ? 366U : 365U;
    if (days < n) break;
    days -= n;
    ++year;
  }
  unsigned month = 1U;
  for (;;) {
    const std::uint32_t n = days_in_month(year, month);
    if (days < n) break;
    days -= n;
    ++month;
  }
  regs[0] = to_bcd(in_day % 60U);
  regs[1] = to_bcd(in_day / 60U % 60U);
  regs[2] = to_bcd(in_day / 3600U);
  regs[3] = static_cast<std::uint8_t>(1U << ((days_1970 + 4U) % 7U));  // 1970-01-01 was a Thursday
  regs[4] = to_bcd(days + 1U);
  regs[5] = to_bcd(month);
  regs[6] = to_bcd(year);
  return true;
}

int Rx8900::celsius(std::uint8_t raw) noexcept {
  // Manual: (raw * 2 - 187.19) / 3.218. Here in thousandths, rounded.
  const int n = raw * 2000 - 187190;
  return (n + (n < 0 ? -1609 : 1609)) / 3218;
}

bool Rx8900::read(std::uint8_t reg, std::uint8_t* out, std::size_t len) noexcept {
  for (int i = 0; i < kTries; ++i) {
    if (i != 0) bus_.delay_us(kRetryUs);
    if (bus_.read_reg(kAddr, reg, out, len)) return true;
  }
  return false;
}

bool Rx8900::write(std::uint8_t reg, const std::uint8_t* data, std::size_t len) noexcept {
  for (int i = 0; i < kTries; ++i) {
    if (i != 0) bus_.delay_us(kRetryUs);
    if (bus_.write_reg(kAddr, reg, data, len)) return true;
  }
  return false;
}

bool Rx8900::present() noexcept {
  std::uint8_t v = 0;
  return read(kRegControl, &v, 1U);
}

bool Rx8900::valid_time(const std::uint8_t snapshot[kSnapshotRegs], std::uint32_t& t) noexcept {
  const std::uint8_t mark = snapshot[kRegMark];
  if ((snapshot[kRegFlag] & kFlagVlf) != 0U || (mark != kMarkSet && mark != kMarkNotSet)) return false;
  return decode(snapshot, t);
}

bool Rx8900::read_unix(std::uint32_t& t) noexcept {
  std::uint8_t r[kSnapshotRegs] = {};
  return read(kRegSeconds, r, sizeof(r)) && valid_time(r, t);
}

bool Rx8900::write_time(std::uint32_t t, std::uint8_t mark) noexcept {
  std::uint8_t r[kTimeRegs + 1U] = {};
  if (!encode(t, r)) return false;
  r[kRegMark] = mark;
  std::uint8_t ctrl = 0;
  if (!read(kRegControl, &ctrl, 1U)) return false;
  // RESET starts the second over, so that the new time counts from now. Time
  // and mark go in one transfer; VLF is cleared last, so a write that is cut
  // short leaves a chip that still says "lost".
  const auto reset = static_cast<std::uint8_t>(ctrl | kCtrlReset);
  const auto run = static_cast<std::uint8_t>(ctrl & ~kCtrlReset);
  const std::uint8_t flags = kFlagUf | kFlagTf | kFlagAf;  // VLF and VDET to 0
  if (!write(kRegControl, &reset, 1U) || !write(kRegSeconds, r, sizeof(r)) || !write(kRegControl, &run, 1U) ||
      !write(kRegFlag, &flags, 1U)) {
    return false;
  }
  std::uint32_t back = 0;
  return read_unix(back) && back - t <= 2U;
}

bool Rx8900::set_unix(std::uint32_t t) noexcept { return write_time(t, kMarkSet); }

bool Rx8900::power_lost(bool& lost) noexcept {
  std::uint8_t r[kRegFlag - kRegMark + 1U] = {};
  if (!read(kRegMark, r, sizeof(r))) return false;
  lost = r[0] != kMarkSet || (r[kRegFlag - kRegMark] & kFlagVlf) != 0U;
  return true;
}

bool Rx8900::ensure_config(std::uint8_t backup, bool& wrote) noexcept {
  wrote = false;
  const auto right = [&](bool& ok) noexcept {
    std::uint8_t c[3] = {};  // extension, flag, control
    std::uint8_t b = 0;
    if (!read(kRegExtension, c, sizeof(c)) || !read(kRegBackup, &b, 1U)) return false;
    ok = c[0] == kExtIdle && (c[1] & kFlagTf) == 0U && (c[2] & kCtrlUsed) == kCtrlIdle && (b & kBackupUsed) == backup;
    return true;
  };
  bool ok = false;
  if (!right(ok)) return false;
  if (!ok) {
    wrote = true;
    if (!write(kRegBackup, &backup, 1U) || !wake_timer_stop() || !right(ok) || !ok) return false;
  }

  // A calendar the chip says it lost, or one that this driver never started,
  // starts over at 2000-01-01 and stays marked "not set yet".
  std::uint8_t r[kSnapshotRegs] = {};
  std::uint32_t t = 0;
  if (!read(kRegSeconds, r, sizeof(r))) return false;
  if (valid_time(r, t)) return true;
  wrote = true;
  return write_time(kUnixMin, kMarkNotSet);
}

bool Rx8900::wake_timer_stop() noexcept {
  // The idle settings: timer off, INT off, TF cleared, the other flags kept.
  const std::uint8_t c[3] = {kExtIdle, static_cast<std::uint8_t>(kFlagAll & ~kFlagTf), kCtrlIdle};
  return write(kRegExtension, c, sizeof(c));
}

bool Rx8900::wake_timer_start(std::uint32_t seconds) noexcept {
  if (seconds == 0U || seconds > kWakeTimerMaxS) return false;
  // The preset may only be written while the timer is off.
  const std::uint8_t preset[2] = {static_cast<std::uint8_t>(seconds), static_cast<std::uint8_t>(seconds >> 8)};
  const std::uint8_t c[3] = {static_cast<std::uint8_t>(kExtIdle | kExtTe), kFlagAll,
                             static_cast<std::uint8_t>(kCtrlIdle | kCtrlTie)};
  return wake_timer_stop() && write(kRegTimer, preset, sizeof(preset)) && write(kRegExtension, c, sizeof(c));
}

bool Rx8900::wake_timer_fired(bool& fired) noexcept {
  std::uint8_t f = 0;
  if (!read(kRegFlag, &f, 1U)) return false;
  fired = (f & kFlagTf) != 0U;
  return true;
}

}  // namespace knd::drv
