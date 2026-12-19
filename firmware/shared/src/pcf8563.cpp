#include "knd/drivers/pcf8563.hpp"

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

}  // namespace

bool Pcf8563::decode(const std::uint8_t regs[kTimeRegs], std::uint32_t& t) noexcept {
  unsigned sec = 0, min = 0, hour = 0, day = 0, month = 0, year = 0;
  if (!from_bcd(regs[0] & 0x7FU, sec) || !from_bcd(regs[1] & 0x7FU, min) || !from_bcd(regs[2] & 0x3FU, hour) ||
      !from_bcd(regs[3] & 0x3FU, day) || !from_bcd(regs[5] & 0x1FU, month) || !from_bcd(regs[6], year)) {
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

bool Pcf8563::encode(std::uint32_t t, std::uint8_t regs[kTimeRegs]) noexcept {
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
  regs[0] = to_bcd(in_day % 60U);  // VL = 0
  regs[1] = to_bcd(in_day / 60U % 60U);
  regs[2] = to_bcd(in_day / 3600U);
  regs[3] = to_bcd(days + 1U);
  regs[4] = static_cast<std::uint8_t>((days_1970 + 4U) % 7U);  // 1970-01-01 was a Thursday
  regs[5] = to_bcd(month);         // century bit = 0
  regs[6] = to_bcd(year);
  return true;
}

bool Pcf8563::present() noexcept {
  std::uint8_t v = 0;
  return bus_.read_reg(kAddr, kRegCtrl1, &v, 1U);
}

bool Pcf8563::read_unix(std::uint32_t& t) noexcept {
  std::uint8_t r[kTimeRegs] = {};
  if (!bus_.read_reg(kAddr, kRegSeconds, r, kTimeRegs)) return false;
  if ((r[0] & kSecondsVl) != 0U) return false;
  return decode(r, t);
}

bool Pcf8563::set_unix(std::uint32_t t) noexcept {
  std::uint8_t r[kTimeRegs] = {};
  if (!encode(t, r)) return false;
  // One write: the time, VL = 0 and the "time not set" mark cleared together.
  if (!bus_.write_reg(kAddr, kRegSeconds, r, kTimeRegs)) return false;
  std::uint32_t back = 0;
  return read_unix(back) && back - t <= 2U;
}

bool Pcf8563::power_lost(bool& lost) noexcept {
  std::uint8_t r[6] = {};  // seconds .. century_months
  if (!bus_.read_reg(kAddr, kRegSeconds, r, sizeof(r))) return false;
  lost = (r[0] & kSecondsVl) != 0U || (r[5] & kMonthsNotSet) != 0U;
  return true;
}

bool Pcf8563::restart_calendar() noexcept {
  std::uint8_t r[kTimeRegs] = {};
  if (!encode(kUnixMin, r)) return false;
  r[5] = static_cast<std::uint8_t>(r[5] | kMonthsNotSet);
  if (!bus_.write_reg(kAddr, kRegSeconds, r, kTimeRegs)) return false;
  std::uint32_t back = 0;
  bool lost = false;
  return read_unix(back) && back - kUnixMin <= 2U && power_lost(lost) && lost;
}

bool Pcf8563::ensure_config(bool& wrote) noexcept {
  wrote = false;
  std::uint8_t ctrl[2] = {};
  std::uint8_t rest[6] = {};  // four alarms, CLKOUT_control, Timer_control
  if (!bus_.read_reg(kAddr, kRegCtrl1, ctrl, sizeof(ctrl)) ||
      !bus_.read_reg(kAddr, kRegMinuteAlarm, rest, sizeof(rest))) {
    return false;
  }
  bool right = (ctrl[0] & kCtrl1Used) == 0U && (ctrl[1] & kCtrl2Used) == 0U;
  for (int i = 0; i < 4; ++i) right = right && (rest[i] & kAlarmOff) != 0U;
  right = right && (rest[4] & kClkoutFe) == 0U;
  right = right && (rest[5] & (kTimerTe | kTimerTdMask)) == kTimerOff;
  if (!right) {
    const std::uint8_t zero[2] = {0U, 0U};
    const std::uint8_t off[6] = {kAlarmOff, kAlarmOff, kAlarmOff, kAlarmOff, 0U, kTimerOff};
    wrote = true;
    if (!bus_.write_reg(kAddr, kRegCtrl1, zero, sizeof(zero)) ||
        !bus_.write_reg(kAddr, kRegMinuteAlarm, off, sizeof(off))) {
      return false;
    }
    if (!bus_.read_reg(kAddr, kRegCtrl1, ctrl, sizeof(ctrl)) ||
        !bus_.read_reg(kAddr, kRegMinuteAlarm, rest, sizeof(rest))) {
      return false;
    }
    if ((ctrl[0] & kCtrl1Used) != 0U || (ctrl[1] & kCtrl2Used) != 0U || (rest[4] & kClkoutFe) != 0U) return false;
  }

  // A calendar the chip says it lost (VL), or one that holds no date, starts
  // over at 2000-01-01 and stays marked "time not set".
  std::uint8_t r[kTimeRegs] = {};
  if (!bus_.read_reg(kAddr, kRegSeconds, r, kTimeRegs)) return false;
  std::uint32_t t = 0;
  if ((r[0] & kSecondsVl) != 0U || !decode(r, t)) {
    wrote = true;
    return restart_calendar();
  }
  return true;
}

bool Pcf8563::wake_timer_stop() noexcept {
  std::uint8_t c2 = 0;
  if (!bus_.write_reg8(kAddr, kRegTimerCtrl, kTimerOff) || !bus_.read_reg(kAddr, kRegCtrl2, &c2, 1U)) return false;
  // TF and TIE to 0 (INT released). The alarm's own bits stay as they are:
  // AF written as 1 is "no change".
  return bus_.write_reg8(kAddr, kRegCtrl2, static_cast<std::uint8_t>((c2 & kCtrl2Aie) | kCtrl2Af));
}

bool Pcf8563::wake_timer_start(std::uint32_t seconds) noexcept {
  if (seconds == 0U || seconds > kWakeTimerMaxS) return false;
  if (!wake_timer_stop()) return false;
  std::uint8_t c2 = 0;
  if (!bus_.write_reg8(kAddr, kRegTimer, static_cast<std::uint8_t>(seconds)) ||
      !bus_.read_reg(kAddr, kRegCtrl2, &c2, 1U) ||
      !bus_.write_reg8(kAddr, kRegCtrl2, static_cast<std::uint8_t>((c2 & kCtrl2Aie) | kCtrl2Af | kCtrl2Tie))) {
    return false;
  }
  return bus_.write_reg8(kAddr, kRegTimerCtrl, static_cast<std::uint8_t>(kTimerTe | kTimer1Hz));
}

bool Pcf8563::wake_timer_fired(bool& fired) noexcept {
  std::uint8_t c2 = 0;
  if (!bus_.read_reg(kAddr, kRegCtrl2, &c2, 1U)) return false;
  fired = (c2 & kCtrl2Tf) != 0U;
  return true;
}

bool Pcf8563::set_clkout(bool on) noexcept {
  return bus_.write_reg8(kAddr, kRegClkout, on ? kClkoutFe : std::uint8_t{0U});  // FD = 00: 32.768 kHz
}

}  // namespace knd::drv
