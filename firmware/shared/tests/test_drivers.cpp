// Host tests for the shared chip drivers (knd/drivers/) against simulated
// I2C chips. These check framing, register sequences and the safety rules
// (Dock never enables the RV-3028 trickle charger, factory EEOffset bit kept,
// a PCF8563 that lost power is not believed), not the silicon itself; that is
// the bring-up (#6).

#include <cstdint>
#include <cstring>
#include <vector>

#include "check.hpp"
#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/pcf8563.hpp"
#include "knd/drivers/rtc_chip.hpp"
#include "knd/drivers/rv3028.hpp"
#include "knd/drivers/ssd1306.hpp"
#include "knd/vault/crypto.hpp"

using knd::drv::Atecc608;
using knd::drv::Pcf8563;
using knd::drv::RtcChip;
using knd::drv::Rv3028;
using knd::drv::Ssd1306;

namespace {

// ------------------------------------------------------------------ simulated RV-3028
struct SimRv3028 {
  std::uint8_t regs[0x40] = {};
  std::uint8_t eeprom_backup = 0x80;  // factory: EEOffset bit0 = 1, BSM = 00, TCE = 0
  std::uint8_t eeprom_clkout = 0xC0;  // factory: CLKOE = 1, CLKSY = 1, FD = 000
  int eeprom_writes = 0;
  int busy_polls = 0;
  bool refresh_disabled_during_update = false;
  // Periodic countdown timer, written from the Application Manual with plain
  // numbers so that it does not lean on the driver's own constants:
  // value in 0x0A/0x0B (12 bits), Control 1 (0x0F) TRPT bit 7, TE bit 2,
  // TD bits 1:0 (4096 Hz, 64 Hz, 1 Hz, 1/60 Hz), Control 2 (0x10) TIE bit 4,
  // Status (0x0E) TF bit 3. With TIE set the chip pulls INT LOW at the end of
  // the count and lets go by itself 7.8 ms later.
  int int_pulses = 0;
  std::uint32_t countdown = 0;
  bool counting = false;
  std::uint32_t minute_fraction = 0;

  SimRv3028() {
    regs[Rv3028::kRegId] = 0x30;
    regs[Rv3028::kRegStatus] = Rv3028::kStatusPorf;  // first power-up
    regs[Rv3028::kRegEeBackup] = eeprom_backup;
    regs[Rv3028::kRegEeClkout] = eeprom_clkout;
  }
  void write_reg(std::uint8_t r, std::uint8_t v) {
    if (r == Rv3028::kRegStatus) {
      // Flags: writing 0 clears one, writing 1 leaves it as it is. EEbusy is
      // read-only.
      regs[r] = static_cast<std::uint8_t>((regs[r] & Rv3028::kStatusEeBusy) | (regs[r] & v & 0x7FU));
      return;
    }
    if (r == 0x0FU) {
      const bool was_on = (regs[r] & 0x04U) != 0U;
      const bool on = (v & 0x04U) != 0U;
      if (on && !was_on) {  // the count starts from the timer value when TE goes to 1
        countdown = static_cast<std::uint32_t>(regs[0x0A]) | (static_cast<std::uint32_t>(regs[0x0B] & 0x0FU) << 8);
        counting = countdown != 0U;
        minute_fraction = 0;
      }
      if (!on) counting = false;
    }
    if (r == Rv3028::kRegEeCmd && v == Rv3028::kEeCmdUpdateAll) {
      refresh_disabled_during_update = (regs[Rv3028::kRegCtrl1] & Rv3028::kCtrl1Eerd) != 0U;
      eeprom_backup = regs[Rv3028::kRegEeBackup];
      eeprom_clkout = regs[Rv3028::kRegEeClkout];
      ++eeprom_writes;
      regs[Rv3028::kRegStatus] |= Rv3028::kStatusEeBusy;
      busy_polls = 3;
    }
    regs[r] = v;
  }
  std::uint8_t read_reg(std::uint8_t r) {
    if (r == Rv3028::kRegStatus && busy_polls > 0 && --busy_polls == 0) {
      regs[r] &= static_cast<std::uint8_t>(~Rv3028::kStatusEeBusy);
    }
    return regs[r];
  }
  void power_cycle() {  // EEPROM refreshes the RAM mirrors
    regs[Rv3028::kRegEeBackup] = eeprom_backup;
    regs[Rv3028::kRegEeClkout] = eeprom_clkout;
  }
  void timer_tick() {
    if (!counting || --countdown != 0U) return;
    regs[0x0E] |= 0x08U;                        // TF
    if ((regs[0x10] & 0x10U) != 0U) ++int_pulses;  // TIE: INT LOW for 7.8 ms
    if ((regs[0x0F] & 0x80U) != 0U) {           // TRPT: start over
      countdown = static_cast<std::uint32_t>(regs[0x0A]) | (static_cast<std::uint32_t>(regs[0x0B] & 0x0FU) << 8);
    } else {
      counting = false;
    }
  }
  void advance(std::uint32_t seconds) {
    for (std::uint32_t i = 0; i < seconds; ++i) {
      std::uint32_t ticks = 0;
      switch (regs[0x0F] & 0x03U) {
        case 0: ticks = 4096U; break;
        case 1: ticks = 64U; break;
        case 2: ticks = 1U; break;
        default:
          if (++minute_fraction == 60U) {
            minute_fraction = 0;
            ticks = 1U;
          }
          break;
      }
      for (std::uint32_t k = 0; k < ticks; ++k) timer_tick();
    }
  }
};

// ------------------------------------------------------------------ simulated PCF8563
// Keeps its time as plain seconds and builds the BCD registers for each
// transfer with its own slow, obvious calendar code, so the driver's date
// maths is checked against something that is not the driver. Bits the data
// sheet calls unused read back as 1 here (they may be either on the chip).
struct SimPcf8563 {
  bool fitted = false;
  std::uint8_t ctrl1 = 0, ctrl2 = 0, alarm[4] = {}, clkout = 0, timer_ctrl = 0, timer = 0;
  bool vl = true;        // supply was too low
  bool century = false;  // bit 7 of the months register
  bool has_date = false; // false: the time registers hold `raw`, which is no date
  std::uint8_t raw[7] = {};
  std::uint32_t unix = 0;
  std::uint32_t tick_per_transfer = 0;  // the clock moves on between transfers
  std::uint8_t pointer = 0;
  int time_reads = 0;   // transfers that read a time register
  int writes = 0;       // transfers that wrote any register
  // Countdown timer, from the data sheet with plain numbers: Timer_control
  // (0x0E) TE bit 7, TD bits 1:0 (4096 Hz, 64 Hz, 1 Hz, 1/60 Hz), value in
  // 0x0F. At the end of the count TF (Control_status_2 bit 2) is set and the
  // count starts over. With TIE (bit 0) set and TI_TP (bit 4) clear, INT is
  // LOW for as long as TF is set.
  std::uint32_t countdown = 0;
  std::uint32_t minute_fraction = 0;
  bool int_low() const {
    const bool timer = (ctrl2 & 0x04U) != 0U && (ctrl2 & 0x01U) != 0U && (ctrl2 & 0x10U) == 0U;
    const bool alarm_int = (ctrl2 & 0x08U) != 0U && (ctrl2 & 0x02U) != 0U;
    return timer || alarm_int;
  }

  SimPcf8563() { power_on_reset(); }

  void power_on_reset() {
    ctrl1 = Pcf8563::kCtrl1TestC;
    ctrl2 = 0;
    for (auto& a : alarm) a = 0x80;  // AE = 1
    clkout = 0x80;                   // FE = 1 at 32.768 kHz
    timer_ctrl = 0x03;
    timer = 0xA5;
    vl = true;
    century = false;
    has_date = false;
    std::memset(raw, 0, sizeof(raw));  // day 0 of month 0
  }
  void advance(std::uint32_t s) {
    if (has_date && (ctrl1 & Pcf8563::kCtrl1Stop) == 0U) unix += s;
    for (std::uint32_t i = 0; i < s; ++i) {
      if ((timer_ctrl & 0x80U) == 0U) break;
      std::uint32_t ticks = 0;
      switch (timer_ctrl & 0x03U) {
        case 0: ticks = 4096U; break;
        case 1: ticks = 64U; break;
        case 2: ticks = 1U; break;
        default:
          if (++minute_fraction == 60U) {
            minute_fraction = 0;
            ticks = 1U;
          }
          break;
      }
      for (std::uint32_t k = 0; k < ticks; ++k) {
        if (countdown == 0U || --countdown != 0U) continue;
        ctrl2 |= 0x04U;     // TF
        countdown = timer;  // and round again
      }
    }
  }
  void garbage() {  // registers that hold no date although VL is clear
    const std::uint8_t junk[7] = {0x7A, 0x61, 0x3F, 0x00, 0x07, 0x1F, 0xFA};
    std::memcpy(raw, junk, sizeof(raw));
    has_date = false;
    vl = false;
  }

  static std::uint8_t bcd(int v) { return static_cast<std::uint8_t>(((v / 10) << 4) | (v % 10)); }
  static int days_in(int y, int m) {
    static const int k[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return (m == 2 && y % 4 == 0) ? 29 : k[m - 1];  // 2000..2099: every fourth year is a leap year
  }
  // sec, min, hour, day, weekday (0 = Sunday), month, year 0..99
  static void fields(std::uint32_t t, int f[7]) {
    std::uint32_t s = t - 946684800U;  // seconds since 2000-01-01, a Saturday
    std::uint32_t days = s / 86400U;
    s %= 86400U;
    f[0] = static_cast<int>(s % 60U);
    f[1] = static_cast<int>(s / 60U % 60U);
    f[2] = static_cast<int>(s / 3600U);
    f[4] = static_cast<int>((6U + days) % 7U);
    int y = 0;
    while (days >= (y % 4 == 0 ? 366U : 365U)) {
      days -= y % 4 == 0 ? 366U : 365U;
      ++y;
    }
    int m = 1;
    while (days >= static_cast<std::uint32_t>(days_in(y, m))) {
      days -= static_cast<std::uint32_t>(days_in(y, m));
      ++m;
    }
    f[3] = static_cast<int>(days) + 1;
    f[5] = m;
    f[6] = y;
  }
  static bool digits(std::uint8_t v, int& out) {
    if ((v & 0x0FU) > 9U || (v >> 4) > 9U) return false;
    out = (v >> 4) * 10 + (v & 0x0F);
    return true;
  }
  static bool parse(const std::uint8_t r[7], std::uint32_t& t) {
    int s = 0, mi = 0, h = 0, d = 0, mo = 0, y = 0;
    if (!digits(r[0] & 0x7FU, s) || !digits(r[1] & 0x7FU, mi) || !digits(r[2] & 0x3FU, h) ||
        !digits(r[3] & 0x3FU, d) || !digits(r[5] & 0x1FU, mo) || !digits(r[6], y)) {
      return false;
    }
    if (s > 59 || mi > 59 || h > 23 || mo < 1 || mo > 12 || d < 1 || d > days_in(y, mo)) return false;
    std::uint32_t days = 0;
    for (int yy = 0; yy < y; ++yy) days += yy % 4 == 0 ? 366U : 365U;
    for (int mm = 1; mm < mo; ++mm) days += static_cast<std::uint32_t>(days_in(y, mm));
    days += static_cast<std::uint32_t>(d - 1);
    t = 946684800U + days * 86400U + static_cast<std::uint32_t>(h * 3600 + mi * 60 + s);
    return true;
  }
  // Registers 0x02..0x08 without the flags and without the unused bits.
  void time_image(std::uint8_t r[7]) const {
    if (!has_date) {
      std::memcpy(r, raw, 7);
      return;
    }
    int f[7];
    fields(unix, f);
    for (int i = 0; i < 7; ++i) r[i] = i == 4 ? static_cast<std::uint8_t>(f[4]) : bcd(f[i]);
  }
  std::uint8_t reg(std::uint8_t i, const std::uint8_t time[7]) const {
    switch (i) {
      case 0x00: return static_cast<std::uint8_t>(ctrl1 | 0x57U);
      case 0x01: return static_cast<std::uint8_t>(ctrl2 | 0xE0U);
      case 0x02: return static_cast<std::uint8_t>((time[0] & 0x7FU) | (vl ? 0x80U : 0U));
      case 0x03: return static_cast<std::uint8_t>(time[1] | 0x80U);
      case 0x04: return static_cast<std::uint8_t>(time[2] | 0xC0U);
      case 0x05: return static_cast<std::uint8_t>(time[3] | 0xC0U);
      case 0x06: return static_cast<std::uint8_t>(time[4] | 0xF8U);
      case 0x07: return static_cast<std::uint8_t>((time[5] & 0x1FU) | 0x60U | (century ? 0x80U : 0U));
      case 0x08: return time[6];
      case 0x09: return alarm[0];
      case 0x0A: return static_cast<std::uint8_t>(alarm[1] | 0x40U);
      case 0x0B: return static_cast<std::uint8_t>(alarm[2] | 0x40U);
      case 0x0C: return static_cast<std::uint8_t>(alarm[3] | 0x78U);
      case 0x0D: return static_cast<std::uint8_t>(clkout | 0x7CU);
      case 0x0E: return static_cast<std::uint8_t>(timer_ctrl | 0x7CU);
      default: return timer;
    }
  }
  bool write(const std::uint8_t* d, std::size_t n) {
    if (n == 0U) return true;
    pointer = static_cast<std::uint8_t>(d[0] & 0x0FU);
    if (n == 1U) return true;
    std::uint8_t time[7];
    time_image(time);  // the counters stand still during a transfer
    bool time_written = false;
    for (std::size_t i = 1; i < n; ++i) {
      const std::uint8_t v = d[i];
      switch (pointer) {
        case 0x00: ctrl1 = static_cast<std::uint8_t>(v & Pcf8563::kCtrl1Used); break;
        case 0x01:
          // AF (bit 3) and TF (bit 2): writing 0 clears one, writing 1 leaves it as it is.
          ctrl2 = static_cast<std::uint8_t>((v & 0x13U) | (ctrl2 & v & 0x0CU));
          break;
        case 0x09: alarm[0] = v; break;
        case 0x0A: alarm[1] = static_cast<std::uint8_t>(v & 0xBFU); break;
        case 0x0B: alarm[2] = static_cast<std::uint8_t>(v & 0xBFU); break;
        case 0x0C: alarm[3] = static_cast<std::uint8_t>(v & 0x87U); break;
        case 0x0D: clkout = static_cast<std::uint8_t>(v & 0x83U); break;
        case 0x0E:
          if ((v & 0x80U) != 0U && (timer_ctrl & 0x80U) == 0U) {  // TE 0 -> 1: count from the value
            countdown = timer;
            minute_fraction = 0;
          }
          timer_ctrl = static_cast<std::uint8_t>(v & 0x83U);
          break;
        case 0x0F: timer = v; break;
        default:
          time[pointer - 2U] = v;
          time_written = true;
          if (pointer == 0x02U) vl = (v & 0x80U) != 0U;
          if (pointer == 0x07U) century = (v & 0x80U) != 0U;
          break;
      }
      pointer = static_cast<std::uint8_t>((pointer + 1U) & 0x0FU);
    }
    if (time_written) {
      has_date = parse(time, unix);
      if (!has_date) std::memcpy(raw, time, 7);
    }
    ++writes;
    advance(tick_per_transfer);
    return true;
  }
  bool read(std::uint8_t first, std::uint8_t* out, std::size_t n) {
    std::uint8_t time[7];
    time_image(time);
    pointer = static_cast<std::uint8_t>(first & 0x0FU);
    bool time_read = false;
    for (std::size_t i = 0; i < n; ++i) {
      time_read = time_read || (pointer >= 0x02U && pointer <= 0x08U);
      out[i] = reg(pointer, time);
      pointer = static_cast<std::uint8_t>((pointer + 1U) & 0x0FU);
    }
    if (time_read) ++time_reads;
    advance(tick_per_transfer);
    return true;
  }
};

// ------------------------------------------------------------------ simulated ATECC608B
struct SimAtecc {
  bool awake = false;
  std::uint8_t slot_key[16][32] = {};
  std::vector<std::uint8_t> pending;  // next response
  bool hmac_started = false;
  std::uint8_t hmac_slot = 0;
  int busy_reads = 0;

  static void finish(std::vector<std::uint8_t>& r) {
    const std::uint16_t c = Atecc608::crc16(r.data(), r.size() - 2U);
    r[r.size() - 2U] = static_cast<std::uint8_t>(c);
    r[r.size() - 1U] = static_cast<std::uint8_t>(c >> 8);
  }
  void status(std::uint8_t s) {
    pending = {4, s, 0, 0};
    finish(pending);
  }
  void data(const std::uint8_t* d, std::size_t n) {
    pending.assign(n + 3U, 0);
    pending[0] = static_cast<std::uint8_t>(n + 3U);
    std::memcpy(pending.data() + 1, d, n);
    finish(pending);
  }
  bool write(const std::uint8_t* d, std::size_t n) {
    if (!awake) return false;
    if (n == 1U && (d[0] == Atecc608::kWordSleep || d[0] == Atecc608::kWordIdle)) {
      awake = false;
      hmac_started = false;
      return true;
    }
    if (d[0] != Atecc608::kWordCommand || n < 8U || d[1] != n - 1U) return false;
    const std::uint16_t c = Atecc608::crc16(d + 1, n - 3U);
    if (d[n - 2U] != static_cast<std::uint8_t>(c) || d[n - 1U] != static_cast<std::uint8_t>(c >> 8)) {
      status(0xFF);
      return true;
    }
    const std::uint8_t op = d[2], p1 = d[3];
    const auto p2 = static_cast<std::uint16_t>(d[4] | (d[5] << 8));
    const std::uint8_t* in = d + 6;
    const std::size_t in_len = n - 8U;
    busy_reads = 2;
    if (op == Atecc608::kOpInfo) {
      const std::uint8_t rev[4] = {0x00, 0x00, 0x60, 0x03};
      data(rev, 4);
    } else if (op == Atecc608::kOpSha && p1 == Atecc608::kShaHmacStart) {
      hmac_started = true;
      hmac_slot = static_cast<std::uint8_t>(p2);
      status(0);
    } else if (op == Atecc608::kOpSha &&
               p1 == (Atecc608::kShaHmacEnd608 | Atecc608::kShaTargetOutOnly) && hmac_started &&
               p2 == in_len) {
      std::uint8_t mac[32];
      knd::crypto::hmac_sha256(slot_key[hmac_slot], 32, in, in_len, mac);
      data(mac, 32);
      hmac_started = false;
    } else if (op == Atecc608::kOpRead && p1 == (Atecc608::kZoneConfig | Atecc608::kZone32) && p2 == 0) {
      std::uint8_t cfg[32] = {0x01, 0x23, 0xAA, 0xBB, 0, 0, 0x60, 0x02, 0x11, 0x22, 0x33, 0x44, 0xEE};
      data(cfg, 32);
    } else {
      status(0x03);  // parse error
    }
    return true;
  }
  bool read(std::uint8_t* out, std::size_t n) {
    if (!awake || pending.empty()) return false;
    if (busy_reads > 0) {
      --busy_reads;
      return false;  // NACK while executing
    }
    if (n > pending.size()) return false;
    std::memcpy(out, pending.data(), n);
    pending.erase(pending.begin(), pending.begin() + static_cast<long>(n));
    return true;
  }
};

// ------------------------------------------------------------------ bus
class SimBus final : public knd::drv::II2c {
 public:
  SimRv3028 rtc;
  bool rv_fitted = true;
  SimPcf8563 pcf;  // on the bus when pcf.fitted
  SimAtecc se;
  std::vector<std::uint8_t> oled_cmds;
  std::size_t oled_data_bytes = 0;
  std::uint32_t slept_us = 0;
  bool wake_pulse_seen = false;

  bool write(std::uint8_t addr, const std::uint8_t* d, std::size_t n) noexcept override {
    if (addr == 0x00U) {
      wake_pulse_seen = true;
      se.awake = true;
      se.status(Atecc608::kStatusAfterWake);
      se.busy_reads = 0;
      return false;  // NACK
    }
    if (addr == Rv3028::kAddr) {
      if (!rv_fitted) return false;
      if (n == 0U) return true;
      for (std::size_t i = 1; i < n; ++i) rtc.write_reg(static_cast<std::uint8_t>(d[0] + i - 1U), d[i]);
      return true;
    }
    if (addr == Pcf8563::kAddr) return pcf.fitted && pcf.write(d, n);
    if (addr == Atecc608::kAddr) return se.write(d, n);
    if (addr == Ssd1306::kAddr) {
      if (n < 2U) return false;
      if (d[0] == Ssd1306::kCtrlCmd) {
        for (std::size_t i = 1; i < n; ++i) oled_cmds.push_back(d[i]);
      } else if (d[0] == Ssd1306::kCtrlData) {
        oled_data_bytes += n - 1U;
      }
      return true;
    }
    return false;
  }
  bool read(std::uint8_t addr, std::uint8_t* out, std::size_t n) noexcept override {
    if (addr == Atecc608::kAddr) return se.read(out, n);
    return false;
  }
  bool write_read(std::uint8_t addr, const std::uint8_t* w, std::size_t wn, std::uint8_t* out,
                  std::size_t rn) noexcept override {
    if (wn != 1U) return false;
    if (addr == Pcf8563::kAddr) return pcf.fitted && pcf.read(w[0], out, rn);
    if (addr != Rv3028::kAddr || !rv_fitted) return false;
    for (std::size_t i = 0; i < rn; ++i) out[i] = rtc.read_reg(static_cast<std::uint8_t>(w[0] + i));
    return true;
  }
  void delay_us(std::uint32_t us) noexcept override { slept_us += us; }
};

void test_rv3028() {
  // Key config: level switching + trickle 3k, EEOffset bit kept.
  const std::uint8_t key = Rv3028::backup_value(0x80, Rv3028::kKeyConfig);
  CHECK_EQ(key, 0x80 | Rv3028::kBackupTce | Rv3028::kBackupFede | (3U << 2));
  // Dock config: never TCE, whatever the chip had before.
  const std::uint8_t dock = Rv3028::backup_value(0xFF, Rv3028::kDockConfig);
  CHECK((dock & Rv3028::kBackupTce) == 0U);
  CHECK((dock & 0x80U) != 0U);
  CHECK_EQ(dock & Rv3028::kBackupBsmMask, 3U << 2);
  CHECK_EQ(Rv3028::clkout_value(0xC0, Rv3028::kDockConfig), 0x40);
  // Key: CLKOUT off as well. No Key image uses the STM32 LSE, and the output
  // costs about 1.6 uA in sleep. CLKSY (bit 6) is left as it was.
  CHECK_EQ(Rv3028::clkout_value(0xC0, Rv3028::kKeyConfig), 0x40);
  // A config that asks for the clock gets 32.768 kHz (FD = 000).
  const Rv3028::Config with_clock{Rv3028::Bsm::kLevel, true, Rv3028::Tcr::k3k, true};
  CHECK_EQ(Rv3028::clkout_value(0x47, with_clock), 0xC0);

  SimBus bus;
  Rv3028 rtc(bus);
  CHECK(rtc.present());
  bool lost = false;
  CHECK(rtc.power_lost(lost) && lost);

  bool wrote = false;
  CHECK(rtc.ensure_config(Rv3028::kKeyConfig, wrote));
  CHECK(wrote);
  CHECK_EQ(bus.rtc.eeprom_writes, 1);
  CHECK(bus.rtc.refresh_disabled_during_update);
  CHECK((bus.rtc.regs[Rv3028::kRegCtrl1] & Rv3028::kCtrl1Eerd) == 0U);  // refresh back on
  CHECK_EQ(bus.rtc.eeprom_backup, key);
  CHECK_EQ(bus.rtc.eeprom_clkout, 0x40);  // factory 0xC0 with CLKOE cleared
  // Second boot: nothing to write (no EEPROM wear).
  bus.rtc.power_cycle();
  CHECK(rtc.ensure_config(Rv3028::kKeyConfig, wrote));
  CHECK(!wrote);
  CHECK_EQ(bus.rtc.eeprom_writes, 1);

  // Bring-up R2 (STM32 LSE in bypass mode) needs the clock for a few minutes:
  // set_clkout() changes the RAM mirror only. No EEPROM write, and the chip's
  // next refresh from EEPROM (power-up, or daily at 00:00) turns it off again.
  CHECK(rtc.set_clkout(true));
  CHECK_EQ(bus.rtc.regs[Rv3028::kRegEeClkout], 0xC0);
  CHECK_EQ(bus.rtc.eeprom_writes, 1);
  CHECK_EQ(bus.rtc.eeprom_clkout, 0x40);
  CHECK(rtc.set_clkout(false));
  CHECK_EQ(bus.rtc.regs[Rv3028::kRegEeClkout], 0x40);
  CHECK(rtc.set_clkout(true));
  bus.rtc.power_cycle();
  CHECK_EQ(bus.rtc.regs[Rv3028::kRegEeClkout], 0x40);
  CHECK_EQ(bus.rtc.eeprom_writes, 1);

  // A Key RTC moved onto a Dock board gets its trickle charger turned off.
  CHECK(rtc.ensure_config(Rv3028::kDockConfig, wrote));
  CHECK(wrote);
  CHECK((bus.rtc.eeprom_backup & Rv3028::kBackupTce) == 0U);
  CHECK((bus.rtc.eeprom_clkout & Rv3028::kClkoutOe) == 0U);

  // UNIX time set clears PORF; read back little-endian.
  CHECK(rtc.set_unix(0x6789ABCDU));
  CHECK_EQ(bus.rtc.regs[Rv3028::kRegUnix0], 0xCD);
  CHECK_EQ(bus.rtc.regs[Rv3028::kRegUnix0 + 3], 0x67);
  CHECK(rtc.power_lost(lost) && !lost);
  std::uint32_t t = 0;
  CHECK(rtc.read_unix(t));
  CHECK_EQ(t, 0x6789ABCDU);
}

// The clock chip's countdown timer pulls its INT pin LOW after a number of
// seconds. With that pin wired to the STM32 (PC13) it is the "clock alarm"
// that can wake the Key from STOP2 (bring-up 3.6).
void rv3028_wake_timer_pulls_int_once_after_the_time() {
  SimBus bus;
  Rv3028 rtc(bus);
  bool fired = true;
  CHECK(rtc.wake_timer_start(10U));
  bus.rtc.advance(9U);
  CHECK_EQ(bus.rtc.int_pulses, 0);
  CHECK(rtc.wake_timer_fired(fired) && !fired);
  bus.rtc.advance(1U);
  CHECK_EQ(bus.rtc.int_pulses, 1);
  CHECK(rtc.wake_timer_fired(fired) && fired);
  bus.rtc.advance(600U);  // one shot: it does not come round again
  CHECK_EQ(bus.rtc.int_pulses, 1);
}

void rv3028_wake_timer_takes_the_full_12_bits() {
  SimBus bus;
  Rv3028 rtc(bus);
  CHECK(rtc.wake_timer_start(Rv3028::kWakeTimerMaxS));  // 4095 s, a little over 68 min
  bus.rtc.advance(4094U);
  CHECK_EQ(bus.rtc.int_pulses, 0);
  bus.rtc.advance(1U);
  CHECK_EQ(bus.rtc.int_pulses, 1);
}

void rv3028_wake_timer_started_again_counts_from_the_start() {
  SimBus bus;
  Rv3028 rtc(bus);
  CHECK(rtc.wake_timer_start(10U));
  bus.rtc.advance(6U);
  CHECK(rtc.wake_timer_start(10U));
  bus.rtc.advance(9U);
  CHECK_EQ(bus.rtc.int_pulses, 0);
  bus.rtc.advance(1U);
  CHECK_EQ(bus.rtc.int_pulses, 1);
  // ... and a start after it fired clears the old flag first.
  bool fired = true;
  CHECK(rtc.wake_timer_start(5U));
  CHECK(rtc.wake_timer_fired(fired) && !fired);
}

void rv3028_wake_timer_stop() {
  SimBus bus;
  Rv3028 rtc(bus);
  bool fired = true;
  CHECK(rtc.wake_timer_start(5U));
  CHECK(rtc.wake_timer_stop());
  bus.rtc.advance(60U);
  CHECK_EQ(bus.rtc.int_pulses, 0);
  CHECK(rtc.wake_timer_fired(fired) && !fired);
  // Stopping after it fired clears the flag, so the next one can be seen.
  CHECK(rtc.wake_timer_start(3U));
  bus.rtc.advance(3U);
  CHECK(rtc.wake_timer_fired(fired) && fired);
  CHECK(rtc.wake_timer_stop());
  CHECK(rtc.wake_timer_fired(fired) && !fired);
  CHECK_EQ(bus.rtc.regs[0x10] & 0x10U, 0U);  // and INT is no longer driven by the timer (TIE = 0)
}

void rv3028_wake_timer_leaves_the_rest_of_the_chip_alone() {
  SimBus bus;
  Rv3028 rtc(bus);
  // "Power was lost" (PORF) must survive: it is what stops TOTP codes from a
  // clock nobody has set. So must the other flags and settings.
  bus.rtc.regs[0x0E] = 0x01U | 0x20U | 0x04U;  // PORF, BSF, AF
  bus.rtc.regs[0x0F] = 0x20U | 0x10U;          // WADA, USEL
  bus.rtc.regs[0x10] = 0x02U | 0x08U;          // 12_24, AIE
  CHECK(rtc.wake_timer_start(7U));
  bus.rtc.advance(7U);
  CHECK(rtc.wake_timer_stop());
  CHECK_EQ(bus.rtc.regs[0x0E], 0x01U | 0x20U | 0x04U);
  CHECK_EQ(bus.rtc.regs[0x0F] & 0x78U, 0x20U | 0x10U);  // and EERD (bit 3) still 0
  CHECK_EQ(bus.rtc.regs[0x10], 0x02U | 0x08U);
  CHECK_EQ(bus.rtc.eeprom_writes, 0);
  bool lost = false;
  CHECK(rtc.power_lost(lost) && lost);
}

void rv3028_wake_timer_limits() {
  SimBus bus;
  Rv3028 rtc(bus);
  CHECK(!rtc.wake_timer_start(0U));
  CHECK(!rtc.wake_timer_start(Rv3028::kWakeTimerMaxS + 1U));
  CHECK_EQ(bus.rtc.regs[0x0F] & 0x04U, 0U);  // nothing started
  bus.rtc.advance(5000U);
  CHECK_EQ(bus.rtc.int_pulses, 0);
  // No chip: every call fails.
  bus.rv_fitted = false;
  bool fired = false;
  CHECK(!rtc.wake_timer_start(5U));
  CHECK(!rtc.wake_timer_stop());
  CHECK(!rtc.wake_timer_fired(fired));
}

void test_rv3028_wake_timer() {
  rv3028_wake_timer_pulls_int_once_after_the_time();
  rv3028_wake_timer_takes_the_full_12_bits();
  rv3028_wake_timer_started_again_counts_from_the_start();
  rv3028_wake_timer_stop();
  rv3028_wake_timer_leaves_the_rest_of_the_chip_alone();
  rv3028_wake_timer_limits();
}

// ------------------------------------------------------------------ PCF8563
constexpr std::uint32_t kDec19 = 1797664365U;  // 2026-12-19 07:12:45 UTC, a Saturday

void pcf8563_calendar_maths() {
  std::uint8_t r[7];
  CHECK(Pcf8563::encode(946684800U, r));  // 2000-01-01 00:00:00, a Saturday
  const std::uint8_t y2k[7] = {0x00, 0x00, 0x00, 0x01, 0x06, 0x01, 0x00};
  CHECK_MEM(r, y2k, 7);
  CHECK(Pcf8563::encode(kDec19, r));
  const std::uint8_t dec19[7] = {0x45, 0x12, 0x07, 0x19, 0x06, 0x12, 0x26};
  CHECK_MEM(r, dec19, 7);
  CHECK(Pcf8563::encode(1709251199U, r));  // 2024-02-29 23:59:59, a Thursday
  const std::uint8_t leap_day[7] = {0x59, 0x59, 0x23, 0x29, 0x04, 0x02, 0x24};
  CHECK_MEM(r, leap_day, 7);
  CHECK(Pcf8563::encode(4102444799U, r));  // 2099-12-31 23:59:59, a Thursday
  const std::uint8_t last[7] = {0x59, 0x59, 0x23, 0x31, 0x04, 0x12, 0x99};
  CHECK_MEM(r, last, 7);
  // The chip's calendar only covers 2000..2099.
  CHECK(!Pcf8563::encode(946684799U, r));
  CHECK(!Pcf8563::encode(4102444800U, r));

  std::uint32_t t = 0;
  CHECK(Pcf8563::decode(y2k, t));
  CHECK_EQ(t, 946684800U);
  CHECK(Pcf8563::decode(dec19, t));
  CHECK_EQ(t, kDec19);
  CHECK(Pcf8563::decode(leap_day, t));
  CHECK_EQ(t, 1709251199U);
  CHECK(Pcf8563::decode(last, t));
  CHECK_EQ(t, 4102444799U);
  // The weekday is not used, and neither are VL, the century bit and the bits
  // the chip leaves undefined.
  const std::uint8_t noisy[7] = {0x45 | 0x80, 0x12 | 0x80, 0x07 | 0xC0, 0x19 | 0xC0, 0x03 | 0xF8, 0x12 | 0xE0, 0x26};
  CHECK(Pcf8563::decode(noisy, t));
  CHECK_EQ(t, kDec19);

  // Registers that hold no date.
  const std::uint8_t bad[][7] = {
      {0x60, 0x12, 0x07, 0x19, 0x06, 0x12, 0x26},  // second 60
      {0x4A, 0x12, 0x07, 0x19, 0x06, 0x12, 0x26},  // not BCD
      {0x45, 0x60, 0x07, 0x19, 0x06, 0x12, 0x26},  // minute 60
      {0x45, 0x12, 0x24, 0x19, 0x06, 0x12, 0x26},  // hour 24
      {0x45, 0x12, 0x07, 0x00, 0x06, 0x12, 0x26},  // day 0
      {0x45, 0x12, 0x07, 0x32, 0x06, 0x12, 0x26},  // day 32
      {0x45, 0x12, 0x07, 0x19, 0x06, 0x00, 0x26},  // month 0
      {0x45, 0x12, 0x07, 0x19, 0x06, 0x13, 0x26},  // month 13
      {0x45, 0x12, 0x07, 0x31, 0x06, 0x04, 0x26},  // 31 April
      {0x45, 0x12, 0x07, 0x30, 0x06, 0x02, 0x24},  // 30 February
      {0x45, 0x12, 0x07, 0x29, 0x06, 0x02, 0x25},  // 29 February in 2025
      {0x45, 0x12, 0x07, 0x19, 0x06, 0x12, 0x9A},  // year not BCD
  };
  for (const auto& b : bad) {
    t = 77U;
    CHECK(!Pcf8563::decode(b, t));
  }

  // Across the whole range, against the simulated chip's own calendar.
  int samples = 0;
  for (std::uint64_t u = Pcf8563::kUnixMin; u <= Pcf8563::kUnixMax; u += 3155693U) {
    const auto x = static_cast<std::uint32_t>(u);
    int f[7];
    SimPcf8563::fields(x, f);
    std::uint8_t want[7];
    for (int i = 0; i < 7; ++i) want[i] = i == 4 ? static_cast<std::uint8_t>(f[4]) : SimPcf8563::bcd(f[i]);
    CHECK(Pcf8563::encode(x, r));
    CHECK_MEM(r, want, 7);
    CHECK(Pcf8563::decode(r, t));
    CHECK_EQ(t, x);
    ++samples;
  }
  CHECK(samples >= 1000);
}

struct PcfBench {
  SimBus bus;
  Pcf8563 rtc{bus};
  PcfBench() {
    bus.rv_fitted = false;
    bus.pcf.fitted = true;
  }
  std::uint32_t time() {
    std::uint32_t t = 0;
    CHECK(rtc.read_unix(t));
    return t;
  }
  bool lost() {
    bool l = false;
    CHECK(rtc.power_lost(l));
    return l;
  }
};

void pcf8563_first_power_up() {
  PcfBench b;
  CHECK(b.rtc.present());
  CHECK(b.lost());
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));  // VL is set: the calendar holds nothing yet

  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(wrote);
  CHECK((b.bus.pcf.clkout & Pcf8563::kClkoutFe) == 0U);  // the 32 kHz output is on after power-up
  CHECK_EQ(b.bus.pcf.ctrl1, 0);                          // TESTC cleared, clock not stopped
  CHECK_EQ(b.bus.pcf.ctrl2, 0);                          // no interrupts
  CHECK_EQ(b.bus.pcf.timer_ctrl, Pcf8563::kTimerOff);
  for (const std::uint8_t a : b.bus.pcf.alarm) CHECK((a & Pcf8563::kAlarmOff) != 0U);
  CHECK(!b.bus.pcf.vl);

  // The calendar counts again, from 2000-01-01, so the Key can measure its
  // time asleep ...
  CHECK_EQ(b.time(), Pcf8563::kUnixMin);
  b.bus.pcf.advance(75U);
  CHECK_EQ(b.time(), Pcf8563::kUnixMin + 75U);
  // ... but nobody has set the time, so it still counts as lost.
  CHECK(b.lost());
}

void pcf8563_reboot_leaves_a_running_clock_alone() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  b.bus.pcf.advance(40U);

  // The MCU restarts (AAA swap) while the clock ran on: nothing is written,
  // and a calendar that was never set is not started over.
  int writes = b.bus.pcf.writes;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(!wrote);
  CHECK_EQ(b.bus.pcf.writes, writes);
  CHECK_EQ(b.time(), Pcf8563::kUnixMin + 40U);
  CHECK(b.lost());

  // The same with the time set.
  CHECK(b.rtc.set_unix(kDec19));
  CHECK(!b.lost());
  CHECK_EQ(b.time(), kDec19);
  b.bus.pcf.advance(3600U);
  writes = b.bus.pcf.writes;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(!wrote);
  CHECK_EQ(b.bus.pcf.writes, writes);
  CHECK_EQ(b.time(), kDec19 + 3600U);
  CHECK(!b.lost());
}

void pcf8563_power_loss_is_remembered_until_the_time_is_set() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.set_unix(kDec19));
  CHECK(!b.lost());

  b.bus.pcf.power_on_reset();  // the backup ran out
  CHECK(b.lost());
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(wrote);
  CHECK((b.bus.pcf.clkout & Pcf8563::kClkoutFe) == 0U);
  CHECK_EQ(b.time(), Pcf8563::kUnixMin);
  CHECK(b.lost());  // still, after the restart and however often the MCU boots
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.lost());

  CHECK(b.rtc.set_unix(kDec19 + 500U));
  CHECK(!b.lost());
  CHECK_EQ(b.time(), kDec19 + 500U);
}

void pcf8563_low_supply_flag_stops_the_time_being_used() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.set_unix(kDec19));

  // The supply dipped under about 0.9 V: the date still looks fine, but the
  // chip says it may have stopped counting.
  b.bus.pcf.vl = true;
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));
  CHECK(b.lost());
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(wrote);
  CHECK_EQ(b.time(), Pcf8563::kUnixMin);
  CHECK(b.lost());
}

void pcf8563_registers_without_a_date() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.set_unix(kDec19));

  b.bus.pcf.garbage();  // VL clear, but no date in the registers
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));
  // The next boot treats it like a power loss.
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(wrote);
  CHECK_EQ(b.time(), Pcf8563::kUnixMin);
  CHECK(b.lost());
}

void pcf8563_settings_are_put_back() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.set_unix(kDec19));

  b.bus.pcf.ctrl1 = Pcf8563::kCtrl1Stop;  // clock halted
  b.bus.pcf.clkout = 0x83U;               // output on at 1 Hz
  b.bus.pcf.ctrl2 = 0x03U;                // interrupts on
  b.bus.pcf.timer_ctrl = 0x80U;           // timer running
  b.bus.pcf.alarm[1] = 0x12U;             // hour alarm on
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(wrote);
  CHECK_EQ(b.bus.pcf.ctrl1, 0);
  CHECK_EQ(b.bus.pcf.ctrl2, 0);
  CHECK((b.bus.pcf.clkout & Pcf8563::kClkoutFe) == 0U);
  CHECK_EQ(b.bus.pcf.timer_ctrl, Pcf8563::kTimerOff);
  CHECK((b.bus.pcf.alarm[1] & Pcf8563::kAlarmOff) != 0U);
  // The time is not touched by that.
  CHECK_EQ(b.time(), kDec19);
  CHECK(!b.lost());
}

void pcf8563_time_is_read_in_one_transfer() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.set_unix(1798761599U));  // 2026-12-31 23:59:59
  // The clock moves on a second after every transfer. Registers fetched one
  // by one would mix the old year with the new one.
  b.bus.pcf.tick_per_transfer = 1U;
  const int reads = b.bus.pcf.time_reads;
  CHECK_EQ(b.time(), 1798761599U);
  CHECK_EQ(b.time(), 1798761600U);  // 2027-01-01 00:00:00
  CHECK_EQ(b.bus.pcf.time_reads, reads + 2);
}

void pcf8563_set_time_limits() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  const int writes = b.bus.pcf.writes;
  CHECK(!b.rtc.set_unix(Pcf8563::kUnixMin - 1U));  // 1999
  CHECK(!b.rtc.set_unix(Pcf8563::kUnixMax + 1U));  // 2100
  CHECK(!b.rtc.set_unix(0U));
  CHECK_EQ(b.bus.pcf.writes, writes);
  CHECK(b.lost());
  CHECK(b.rtc.set_unix(Pcf8563::kUnixMax));
  CHECK_EQ(b.time(), Pcf8563::kUnixMax);
  CHECK(!b.lost());
}

void pcf8563_clkout_switch() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.set_clkout(true));  // for measuring the crystal at the test pad
  CHECK_EQ(b.bus.pcf.clkout, Pcf8563::kClkoutFe);  // enabled, 32.768 kHz
  CHECK(b.rtc.set_clkout(false));
  CHECK_EQ(b.bus.pcf.clkout, 0);
  // Left on by mistake: the next boot switches it off.
  CHECK(b.rtc.set_clkout(true));
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(wrote);
  CHECK_EQ(b.bus.pcf.clkout, 0);
}

void pcf8563_not_fitted() {
  PcfBench b;
  b.bus.pcf.fitted = false;
  bool flag = false;
  std::uint32_t t = 0;
  CHECK(!b.rtc.present());
  CHECK(!b.rtc.read_unix(t));
  CHECK(!b.rtc.set_unix(kDec19));
  CHECK(!b.rtc.power_lost(flag));
  CHECK(!b.rtc.ensure_config(flag));
  CHECK(!b.rtc.set_clkout(false));
}

// The PCF8563's timer holds INT LOW from the end of the count until the flag
// is cleared (the RV-3028 only pulses it).
void pcf8563_wake_timer_holds_int_low_after_the_time() {
  PcfBench b;
  bool wrote = false, fired = true;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.wake_timer_start(10U));
  b.bus.pcf.advance(9U);
  CHECK(!b.bus.pcf.int_low());
  CHECK(b.rtc.wake_timer_fired(fired) && !fired);
  b.bus.pcf.advance(1U);
  CHECK(b.bus.pcf.int_low());
  CHECK(b.rtc.wake_timer_fired(fired) && fired);
  b.bus.pcf.advance(600U);
  CHECK(b.bus.pcf.int_low());  // until somebody clears it
  CHECK(b.rtc.wake_timer_stop());
  CHECK(!b.bus.pcf.int_low());
  CHECK(b.rtc.wake_timer_fired(fired) && !fired);
  b.bus.pcf.advance(600U);
  CHECK(!b.bus.pcf.int_low());  // the timer is off: it does not come back
}

void pcf8563_wake_timer_started_again_counts_from_the_start() {
  PcfBench b;
  bool wrote = false, fired = true;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.wake_timer_start(10U));
  b.bus.pcf.advance(6U);
  CHECK(b.rtc.wake_timer_start(10U));
  b.bus.pcf.advance(9U);
  CHECK(!b.bus.pcf.int_low());
  b.bus.pcf.advance(1U);
  CHECK(b.bus.pcf.int_low());
  // A start after it fired lets go of INT and clears the old flag first.
  CHECK(b.rtc.wake_timer_start(Pcf8563::kWakeTimerMaxS));  // 255 s
  CHECK(!b.bus.pcf.int_low());
  CHECK(b.rtc.wake_timer_fired(fired) && !fired);
  b.bus.pcf.advance(254U);
  CHECK(!b.bus.pcf.int_low());
  b.bus.pcf.advance(1U);
  CHECK(b.bus.pcf.int_low());
}

void pcf8563_wake_timer_leaves_the_clock_alone() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.set_unix(kDec19));
  CHECK(b.rtc.wake_timer_start(20U));
  b.bus.pcf.advance(20U);
  CHECK(b.rtc.wake_timer_stop());
  CHECK_EQ(b.time(), kDec19 + 20U);
  CHECK(!b.lost());
  // After a stop the chip is as the boot check wants it: nothing to write.
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(!wrote);
}

void pcf8563_wake_timer_is_off_after_a_reboot() {
  PcfBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(wrote));
  CHECK(b.rtc.wake_timer_start(10U));
  CHECK(b.rtc.ensure_config(wrote));  // the MCU restarted while the timer ran
  CHECK(wrote);
  b.bus.pcf.advance(600U);
  CHECK(!b.bus.pcf.int_low());
}

void pcf8563_wake_timer_limits() {
  PcfBench b;
  bool wrote = false, fired = false;
  CHECK(b.rtc.ensure_config(wrote));
  const int writes = b.bus.pcf.writes;
  CHECK(!b.rtc.wake_timer_start(0U));
  CHECK(!b.rtc.wake_timer_start(Pcf8563::kWakeTimerMaxS + 1U));
  CHECK_EQ(b.bus.pcf.writes, writes);  // refused without touching the chip
  b.bus.pcf.fitted = false;
  CHECK(!b.rtc.wake_timer_start(5U));
  CHECK(!b.rtc.wake_timer_stop());
  CHECK(!b.rtc.wake_timer_fired(fired));
}

void test_pcf8563() {
  pcf8563_wake_timer_holds_int_low_after_the_time();
  pcf8563_wake_timer_started_again_counts_from_the_start();
  pcf8563_wake_timer_leaves_the_clock_alone();
  pcf8563_wake_timer_is_off_after_a_reboot();
  pcf8563_wake_timer_limits();
  pcf8563_calendar_maths();
  pcf8563_first_power_up();
  pcf8563_reboot_leaves_a_running_clock_alone();
  pcf8563_power_loss_is_remembered_until_the_time_is_set();
  pcf8563_low_supply_flag_stops_the_time_being_used();
  pcf8563_registers_without_a_date();
  pcf8563_settings_are_put_back();
  pcf8563_time_is_read_in_one_transfer();
  pcf8563_set_time_limits();
  pcf8563_clkout_switch();
  pcf8563_not_fitted();
}

// ------------------------------------------------------------------ RtcChip (whichever clock is fitted)
void rtc_chip_finds_the_rv3028() {
  SimBus bus;  // RV-3028 at 0x52, nothing at 0x51
  RtcChip rtc(bus, RtcChip::Board::kKey);
  CHECK(rtc.kind() == RtcChip::Kind::kNone);
  bool wrote = false;
  CHECK(rtc.begin(wrote));
  CHECK(rtc.kind() == RtcChip::Kind::kRv3028);
  CHECK(std::strcmp(RtcChip::name(rtc.kind()), "RV-3028") == 0);
  // The Key settings went into its EEPROM: backup switch-over and the charger
  // for C_VB1..4.
  CHECK(wrote);
  CHECK_EQ(bus.rtc.eeprom_backup, Rv3028::backup_value(0x80, Rv3028::kKeyConfig));
  CHECK((bus.rtc.eeprom_backup & Rv3028::kBackupTce) != 0U);
  CHECK(rtc.begin(wrote));
  CHECK(!wrote);

  bool lost = false;
  CHECK(rtc.power_lost(lost) && lost);
  CHECK(rtc.set_unix(kDec19));
  CHECK_EQ(bus.rtc.regs[Rv3028::kRegUnix0], kDec19 & 0xFFU);
  CHECK(rtc.power_lost(lost) && !lost);
  std::uint32_t t = 0;
  CHECK(rtc.read_unix(t));
  CHECK_EQ(t, kDec19);
  CHECK(rtc.set_clkout(true));
  CHECK((bus.rtc.regs[Rv3028::kRegEeClkout] & Rv3028::kClkoutOe) != 0U);
  CHECK_EQ(bus.pcf.writes, 0);
}

void rtc_chip_on_the_dock_never_charges_the_coin_cell() {
  SimBus bus;
  RtcChip rtc(bus, RtcChip::Board::kDock);
  bool wrote = false;
  CHECK(rtc.begin(wrote));
  CHECK(wrote);
  CHECK_EQ(bus.rtc.eeprom_backup, Rv3028::backup_value(0x80, Rv3028::kDockConfig));
  CHECK((bus.rtc.eeprom_backup & Rv3028::kBackupTce) == 0U);
}

void rtc_chip_finds_the_pcf8563_adapter() {
  for (const RtcChip::Board board : {RtcChip::Board::kKey, RtcChip::Board::kDock}) {
    SimBus bus;
    bus.rv_fitted = false;
    bus.pcf.fitted = true;
    RtcChip rtc(bus, board);
    bool wrote = false;
    CHECK(rtc.begin(wrote));
    CHECK(wrote);
    CHECK(rtc.kind() == RtcChip::Kind::kPcf8563);
    CHECK(std::strcmp(RtcChip::name(rtc.kind()), "PCF8563") == 0);
    CHECK_EQ(bus.pcf.clkout, 0);  // settings written
    CHECK(rtc.begin(wrote));
    CHECK(!wrote);

    // Same meaning as on the RV-3028: seconds count, but the time is "lost"
    // until it is set.
    std::uint32_t t = 0;
    bool lost = false;
    CHECK(rtc.read_unix(t));
    CHECK_EQ(t, Pcf8563::kUnixMin);
    CHECK(rtc.power_lost(lost) && lost);
    CHECK(rtc.set_unix(kDec19));
    CHECK(rtc.power_lost(lost) && !lost);
    bus.pcf.advance(9U);
    CHECK(rtc.read_unix(t));
    CHECK_EQ(t, kDec19 + 9U);
    CHECK(rtc.set_clkout(true));
    CHECK_EQ(bus.pcf.clkout, Pcf8563::kClkoutFe);
  }
}

void rtc_chip_prefers_the_rv3028() {
  // Both can't be fitted on one board, but if something else answers at 0x51
  // the real clock still wins.
  SimBus bus;
  bus.pcf.fitted = true;
  RtcChip rtc(bus, RtcChip::Board::kKey);
  bool wrote = false;
  CHECK(rtc.begin(wrote));
  CHECK(rtc.kind() == RtcChip::Kind::kRv3028);
  CHECK_EQ(bus.pcf.writes, 0);
}

void rtc_chip_without_a_clock() {
  SimBus bus;
  bus.rv_fitted = false;  // dev boards are built with U11/U104 empty for now
  RtcChip rtc(bus, RtcChip::Board::kKey);
  bool wrote = true, lost = false;
  std::uint32_t t = 0;
  CHECK(!rtc.begin(wrote));
  CHECK(!wrote);
  CHECK(rtc.kind() == RtcChip::Kind::kNone);
  CHECK(std::strcmp(RtcChip::name(rtc.kind()), "none") == 0);
  CHECK(!rtc.read_unix(t));
  CHECK(!rtc.set_unix(kDec19));
  CHECK(!rtc.power_lost(lost));
  CHECK(!rtc.set_clkout(true));

  // A chip that did not answer at boot is found by the next call, and gets
  // its settings then (the PCF8563 forgets them with its supply).
  bus.pcf.fitted = true;
  CHECK(rtc.read_unix(t));
  CHECK_EQ(t, Pcf8563::kUnixMin);
  CHECK(rtc.kind() == RtcChip::Kind::kPcf8563);
  CHECK_EQ(bus.pcf.clkout, 0);
  CHECK(rtc.power_lost(lost) && lost);
}

void rtc_chip_found_late_rv3028() {
  SimBus bus;
  bus.rv_fitted = false;
  RtcChip rtc(bus, RtcChip::Board::kDock);
  bool wrote = false, lost = false;
  CHECK(!rtc.begin(wrote));
  bus.rv_fitted = true;
  CHECK(rtc.power_lost(lost) && lost);
  CHECK(rtc.kind() == RtcChip::Kind::kRv3028);
  CHECK_EQ(bus.rtc.eeprom_writes, 1);  // Dock settings, written once
  CHECK((bus.rtc.eeprom_backup & Rv3028::kBackupTce) == 0U);
  CHECK(rtc.set_unix(kDec19));
  CHECK_EQ(bus.rtc.eeprom_writes, 1);
}

// One call for the bring-up shell and the Key, whichever clock is fitted.
void rtc_chip_wake_timer_on_the_rv3028() {
  SimBus bus;
  RtcChip rtc(bus, RtcChip::Board::kKey);
  bool wrote = false, fired = true;
  CHECK(rtc.begin(wrote));
  CHECK(rtc.wake_after(8U));
  bus.rtc.advance(7U);
  CHECK(rtc.wake_fired(fired) && !fired);
  bus.rtc.advance(1U);
  CHECK_EQ(bus.rtc.int_pulses, 1);
  CHECK(rtc.wake_fired(fired) && fired);
  CHECK(rtc.wake_cancel());
  CHECK(rtc.wake_fired(fired) && !fired);
  CHECK_EQ(bus.pcf.writes, 0);
}

void rtc_chip_wake_timer_on_the_pcf8563_adapter() {
  SimBus bus;
  bus.rv_fitted = false;
  bus.pcf.fitted = true;
  RtcChip rtc(bus, RtcChip::Board::kKey);
  bool wrote = false, fired = true;
  CHECK(rtc.begin(wrote));
  CHECK(rtc.wake_after(8U));
  bus.pcf.advance(7U);
  CHECK(!bus.pcf.int_low());
  CHECK(rtc.wake_fired(fired) && !fired);
  bus.pcf.advance(1U);
  CHECK(bus.pcf.int_low());
  CHECK(rtc.wake_fired(fired) && fired);
  CHECK(rtc.wake_cancel());
  CHECK(!bus.pcf.int_low());
}

void rtc_chip_wake_timer_has_one_limit_for_both_chips() {
  // 255 s is what the smaller chip (PCF8563, 8 bits) can count.
  CHECK_EQ(RtcChip::kWakeMaxS, 255U);
  {
    SimBus bus;
    RtcChip rtc(bus, RtcChip::Board::kKey);
    CHECK(!rtc.wake_after(0U));
    CHECK(!rtc.wake_after(256U));
    CHECK(rtc.wake_after(255U));
  }
  {
    SimBus bus;
    bus.rv_fitted = false;
    bus.pcf.fitted = true;
    RtcChip rtc(bus, RtcChip::Board::kKey);
    CHECK(!rtc.wake_after(0U));
    CHECK(!rtc.wake_after(256U));
    CHECK(rtc.wake_after(255U));
  }
}

void rtc_chip_wake_timer_without_a_clock() {
  SimBus bus;
  bus.rv_fitted = false;
  RtcChip rtc(bus, RtcChip::Board::kKey);
  bool fired = false;
  CHECK(!rtc.wake_after(8U));
  CHECK(!rtc.wake_cancel());
  CHECK(!rtc.wake_fired(fired));
}

void test_rtc_chip() {
  rtc_chip_wake_timer_on_the_rv3028();
  rtc_chip_wake_timer_on_the_pcf8563_adapter();
  rtc_chip_wake_timer_has_one_limit_for_both_chips();
  rtc_chip_wake_timer_without_a_clock();
  rtc_chip_finds_the_rv3028();
  rtc_chip_on_the_dock_never_charges_the_coin_cell();
  rtc_chip_finds_the_pcf8563_adapter();
  rtc_chip_prefers_the_rv3028();
  rtc_chip_without_a_clock();
  rtc_chip_found_late_rv3028();
}

void test_atecc() {
  // CRC: the wake response 04 11 has CRC 0x4333 (bytes 33 43).
  const std::uint8_t wake_resp[4] = {0x04, 0x11, 0x33, 0x43};
  CHECK(Atecc608::check_response(wake_resp, 4));
  // Info command packet (cryptoauthlib reference: 03 07 30 00 00 00 03 5D).
  std::uint8_t pkt[1 + Atecc608::kMaxPacket];
  CHECK_EQ(Atecc608::build_packet(Atecc608::kOpInfo, 0, 0, nullptr, 0, pkt), 8U);
  CHECK_EQ(pkt[0], 0x03);
  CHECK_EQ(pkt[1], 0x07);
  CHECK_EQ(pkt[2], 0x30);
  CHECK_EQ(pkt[6], 0x03);
  CHECK_EQ(pkt[7], 0x5D);

  SimBus bus;
  for (int s = 0; s < 16; ++s) {
    for (int i = 0; i < 32; ++i) bus.se.slot_key[s][i] = static_cast<std::uint8_t>(s * 32 + i);
  }
  Atecc608 se(bus);
  CHECK(se.wake());
  CHECK(bus.wake_pulse_seen);
  CHECK(bus.slept_us >= 1500U);
  std::uint8_t rev[4] = {};
  CHECK(se.info(rev));
  CHECK_EQ(rev[2], 0x60);
  std::uint8_t sn[9] = {};
  CHECK(se.serial_number(sn));
  CHECK_EQ(sn[4], 0x11);
  CHECK_EQ(sn[8], 0xEE);

  std::uint8_t msg[32], out[32], ref[32];
  for (int i = 0; i < 32; ++i) msg[i] = static_cast<std::uint8_t>(0xA0 + i);
  CHECK(se.hmac(5, msg, sizeof(msg), out));
  knd::crypto::hmac_sha256(bus.se.slot_key[5], 32, msg, 32, ref);
  CHECK(std::memcmp(out, ref, 32) == 0);
  CHECK(se.sleep());
  CHECK(!se.info(rev));  // asleep: the chip NACKs
  CHECK(!se.hmac(16, msg, 32, out));
}

void test_ssd1306() {
  SimBus bus;
  Ssd1306 oled(bus);
  CHECK(oled.init());
  CHECK(oled.is_on());
  CHECK_EQ(bus.oled_data_bytes, Ssd1306::kFrameBytes);
  CHECK(bus.oled_cmds.front() == 0xAE);
  CHECK(bus.oled_cmds.back() == 0xAF);
  bus.oled_cmds.clear();
  CHECK(oled.set_on(false));
  // Sleep: display off then charge pump off.
  CHECK(bus.oled_cmds.size() == 3U && bus.oled_cmds[0] == 0xAE && bus.oled_cmds[2] == 0x10);

  knd::drv::TextCanvas c;
  c.text(0, 0, "!", 1);  // '!' = column 2 = 0x5F: rows 0..4 and 6
  CHECK(c.get(2, 0) && c.get(2, 4) && !c.get(2, 5) && c.get(2, 6));
  c.clear();
  c.text(0, 0, "!", 2);
  CHECK(c.get(4, 0) && c.get(5, 1) && !c.get(4, 10) && c.get(4, 12));
}

}  // namespace

int main() {
  test_rv3028();
  test_rv3028_wake_timer();
  test_pcf8563();
  test_rtc_chip();
  test_atecc();
  test_ssd1306();
  return check::finish("shared_test_drivers");
}
