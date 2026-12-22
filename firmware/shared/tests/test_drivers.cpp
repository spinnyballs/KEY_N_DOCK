// Host tests for the shared chip drivers (knd/drivers/) against simulated
// I2C chips. These check framing, register sequences and the safety rules
// (Dock never enables the RV-3028 trickle charger, factory EEOffset bit kept,
// an RX8900 that lost power is not believed), not the silicon itself; that is
// the bring-up (#6).

#include <cstdint>
#include <cstring>
#include <vector>

#include "check.hpp"
#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/rtc_chip.hpp"
#include "knd/drivers/rv3028.hpp"
#include "knd/drivers/rx8900.hpp"
#include "knd/drivers/ssd1306.hpp"
#include "knd/vault/crypto.hpp"

using knd::drv::Atecc608;
using knd::drv::RtcChip;
using knd::drv::Rv3028;
using knd::drv::Rx8900;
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

// ------------------------------------------------------------------ simulated RX8900
// Keeps its time as plain seconds and builds the BCD registers for each
// transfer with its own slow, obvious calendar code, so the driver's date
// maths is checked against something that is not the driver. Register
// addresses and bits are plain numbers from Epson's manual (ETM45E-11), not
// the driver's constants.
struct SimRx8900 {
  bool fitted = false;
  std::uint8_t ram = 0;           // 0x07
  std::uint8_t alarm[3] = {};     // 0x08..0x0A
  std::uint8_t timer[2] = {};     // 0x0B, 0x0C (low 4 bits)
  std::uint8_t ext = 0;           // 0x0D: TEST 7, WADA 6, USEL 5, TE 4, FSEL 3:2, TSEL 1:0
  std::uint8_t flag = 0;          // 0x0E: UF 5, TF 4, AF 3, VLF 1, VDET 0
  std::uint8_t ctrl = 0;          // 0x0F: CSEL 7:6, UIE 5, TIE 4, AIE 3, RESET 0
  std::uint8_t backup = 0;        // 0x18: VDETOFF 3, SWOFF 2, BKSMP 1:0
  bool has_date = false;          // false: the time registers hold `raw`, which is no date
  std::uint8_t raw[7] = {};
  std::uint32_t unix = 0;
  std::uint32_t ms = 0;                 // how far into the current second
  std::uint32_t tick_per_transfer = 0;  // the clock moves on between transfers
  bool oscillating = true;     // takes up to 3 s after the supply comes on; VLF can't be cleared before
  int nacks = 0;               // this many of the next transfers get no answer
  bool test_mode = false;      // somebody set the TEST bit
  std::uint8_t pointer = 0;
  int time_reads = 0;          // transfers that read a time register
  int writes = 0;              // transfers that wrote any register
  std::uint32_t countdown = 0;
  std::uint32_t minute_fraction = 0;
  int int_pulses = 0;          // INT LOW for 7.8 ms at the end of a count, with TIE set

  SimRx8900() { power_on_reset(); }

  void power_on_reset() {
    ext = 0x02;     // TSEL1 = 1, the rest 0
    flag = 0x03;    // VLF and VDET
    ctrl = 0x40;    // CSEL = 01
    backup = 0;
    // The manual calls all other registers undefined. The worst case for the
    // RAM byte is the driver's own "time was set" mark.
    ram = 0xA5;
    timer[0] = 0x5C;
    timer[1] = 0x07;
    alarm[0] = alarm[1] = alarm[2] = 0x19;
    has_date = false;
    const std::uint8_t junk[7] = {0x7A, 0x61, 0x3F, 0x00, 0x00, 0x1F, 0xFA};
    std::memcpy(raw, junk, sizeof(raw));
  }
  void second() {
    if (has_date) ++unix;
    flag |= 0x20U;  // UF: set by every update, whether UIE is on or not
    if ((ext & 0x10U) == 0U) return;
    std::uint32_t ticks = 0;
    switch (ext & 0x03U) {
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
      flag |= 0x10U;                             // TF
      if ((ctrl & 0x10U) != 0U) ++int_pulses;    // TIE
      countdown = preset();                      // and round again
    }
  }
  std::uint32_t preset() const { return timer[0] | (static_cast<std::uint32_t>(timer[1] & 0x0FU) << 8); }
  void advance_ms(std::uint32_t n) {
    ms += n;
    for (; ms >= 1000U; ms -= 1000U) {
      if (oscillating) second();
    }
  }
  void advance(std::uint32_t s) { advance_ms(s * 1000U); }

  static std::uint8_t bcd(int v) { return static_cast<std::uint8_t>(((v / 10) << 4) | (v % 10)); }
  static int days_in(int y, int m) {
    static const int k[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return (m == 2 && y % 4 == 0) ? 29 : k[m - 1];  // 2000..2099: every fourth year is a leap year
  }
  // sec, min, hour, weekday (0 = Sunday), day, month, year 0..99
  static void fields(std::uint32_t t, int f[7]) {
    std::uint32_t s = t - 946684800U;  // seconds since 2000-01-01, a Saturday
    std::uint32_t days = s / 86400U;
    s %= 86400U;
    f[0] = static_cast<int>(s % 60U);
    f[1] = static_cast<int>(s / 60U % 60U);
    f[2] = static_cast<int>(s / 3600U);
    f[3] = static_cast<int>((6U + days) % 7U);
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
    f[4] = static_cast<int>(days) + 1;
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
    if (!digits(r[0], s) || !digits(r[1], mi) || !digits(r[2], h) || !digits(r[4], d) || !digits(r[5], mo) ||
        !digits(r[6], y)) {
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
  // Registers 0x00..0x06 for a time. The weekday is one bit: Sunday 0x01 .. Saturday 0x40.
  static void image(std::uint32_t t, std::uint8_t r[7]) {
    int f[7];
    fields(t, f);
    for (int i = 0; i < 7; ++i) r[i] = i == 3 ? static_cast<std::uint8_t>(1U << f[3]) : bcd(f[i]);
  }
  void time_image(std::uint8_t r[7]) const {
    if (has_date) {
      image(unix, r);
    } else {
      std::memcpy(r, raw, 7);
    }
  }
  std::uint8_t reg(std::uint8_t i, const std::uint8_t time[7]) const {
    if (i <= 0x06U) return time[i];
    if (i >= 0x10U && i <= 0x16U) return time[i - 0x10U];
    switch (i) {
      case 0x07: return ram;
      case 0x08: case 0x09: case 0x0A: return alarm[i - 0x08U];
      case 0x0B: case 0x1B: return timer[0];
      case 0x0C: case 0x1C: return timer[1];
      case 0x0D: case 0x1D: return ext;
      case 0x0E: case 0x1E: return flag;
      case 0x0F: case 0x1F: return ctrl;
      case 0x17: return 0x80;  // temperature
      case 0x18: return backup;
      default: return 0;
    }
  }
  bool answers() {
    if (nacks > 0) {
      --nacks;
      return false;
    }
    return fitted;
  }
  void next() { pointer = static_cast<std::uint8_t>((pointer & 0x10U) | ((pointer + 1U) & 0x0FU)); }
  bool write(const std::uint8_t* d, std::size_t n) {
    if (!answers()) return false;
    if (n == 0U) return true;
    pointer = static_cast<std::uint8_t>(d[0] & 0x1FU);
    if (n == 1U) return true;
    std::uint8_t time[7];
    time_image(time);  // the counters stand still during a transfer
    bool time_written = false;
    bool reset = false;
    for (std::size_t i = 1; i < n; ++i) {
      const std::uint8_t v = d[i];
      if (pointer <= 0x06U) {
        time[pointer] = v;
        time_written = true;
      }
      switch (pointer) {
        case 0x07: ram = v; break;
        case 0x08: case 0x09: case 0x0A: alarm[pointer - 0x08U] = v; break;
        case 0x0B: timer[0] = v; break;
        case 0x0C: timer[1] = v; break;
        case 0x0D:
          if ((v & 0x80U) != 0U) test_mode = true;
          if ((v & 0x10U) != 0U && (ext & 0x10U) == 0U) {  // TE 0 -> 1: count from the preset
            countdown = preset();
            minute_fraction = 0;
          }
          ext = v;
          break;
        case 0x0E:
          // Writing 0 clears a flag, writing 1 leaves it as it is.
          flag = static_cast<std::uint8_t>(flag & v & 0x3BU);
          if (!oscillating) flag |= 0x02U;
          break;
        case 0x0F:
          reset = (v & 0x01U) != 0U;
          ctrl = static_cast<std::uint8_t>(v & 0xF8U);  // RESET clears itself
          break;
        case 0x18: backup = static_cast<std::uint8_t>(v & 0x0FU); break;
        default: break;
      }
      next();
    }
    if (reset) ms = 0;  // at the STOP: the second starts over
    if (time_written) {
      has_date = parse(time, unix);
      if (!has_date) std::memcpy(raw, time, 7);
    }
    ++writes;
    advance(tick_per_transfer);
    return true;
  }
  bool read(std::uint8_t first, std::uint8_t* out, std::size_t n) {
    if (!answers()) return false;
    std::uint8_t time[7];
    time_image(time);
    pointer = static_cast<std::uint8_t>(first & 0x1FU);
    bool time_read = false;
    for (std::size_t i = 0; i < n; ++i) {
      time_read = time_read || pointer <= 0x06U;
      out[i] = reg(pointer, time);
      next();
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
  SimRx8900 rx;  // on the bus when rx.fitted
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
    if (addr == 0x32U) return rx.write(d, n);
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
    if (addr == 0x32U) return rx.read(w[0], out, rn);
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

// ------------------------------------------------------------------ RX8900
constexpr std::uint32_t kDec19 = 1797664365U;  // 2026-12-19 07:12:45 UTC, a Saturday

void rx8900_calendar_maths() {
  std::uint8_t r[7] = {};
  CHECK(Rx8900::encode(946684800U, r));  // 2000-01-01 00:00:00, a Saturday
  const std::uint8_t y2k[7] = {0x00, 0x00, 0x00, 0x40, 0x01, 0x01, 0x00};
  CHECK(std::memcmp(r, y2k, 7) == 0);
  CHECK(Rx8900::encode(kDec19, r));
  const std::uint8_t dec19[7] = {0x45, 0x12, 0x07, 0x40, 0x19, 0x12, 0x26};
  CHECK(std::memcmp(r, dec19, 7) == 0);
  CHECK(Rx8900::encode(1709251199U, r));  // 2024-02-29 23:59:59, a Thursday
  const std::uint8_t leap_day[7] = {0x59, 0x59, 0x23, 0x10, 0x29, 0x02, 0x24};
  CHECK(std::memcmp(r, leap_day, 7) == 0);
  CHECK(Rx8900::encode(4102444799U, r));  // 2099-12-31 23:59:59, a Thursday
  const std::uint8_t last[7] = {0x59, 0x59, 0x23, 0x10, 0x31, 0x12, 0x99};
  CHECK(std::memcmp(r, last, 7) == 0);
  // Outside the chip's century.
  CHECK(!Rx8900::encode(946684799U, r));
  CHECK(!Rx8900::encode(4102444800U, r));

  std::uint32_t t = 0;
  CHECK(Rx8900::decode(y2k, t));
  CHECK_EQ(t, 946684800U);
  CHECK(Rx8900::decode(dec19, t));
  CHECK_EQ(t, kDec19);
  CHECK(Rx8900::decode(leap_day, t));
  CHECK_EQ(t, 1709251199U);
  CHECK(Rx8900::decode(last, t));
  CHECK_EQ(t, 4102444799U);

  // No date: each field out of range or not BCD.
  const std::uint8_t good[7] = {0x45, 0x12, 0x07, 0x40, 0x19, 0x12, 0x26};
  const struct {
    int reg;
    std::uint8_t v;
  } bad[] = {{0, 0x60}, {0, 0x0A}, {1, 0x60}, {1, 0x1F}, {2, 0x24}, {2, 0x1A}, {4, 0x00}, {4, 0x32},
             {4, 0x2B}, {5, 0x00}, {5, 0x13}, {5, 0x0C}, {6, 0xA0}, {6, 0x0F}};
  for (const auto& x : bad) {
    std::uint8_t b[7];
    std::memcpy(b, good, 7);
    b[x.reg] = x.v;
    CHECK(!Rx8900::decode(b, t));
  }
  const std::uint8_t feb30[7] = {0, 0, 0, 0x01, 0x30, 0x02, 0x24};
  const std::uint8_t feb29[7] = {0, 0, 0, 0x01, 0x29, 0x02, 0x25};
  CHECK(!Rx8900::decode(feb30, t));
  CHECK(!Rx8900::decode(feb29, t));  // 2025 is no leap year

  // Against the simulator's own calendar, across the whole century.
  int samples = 0;
  for (std::uint64_t u = Rx8900::kUnixMin; u <= Rx8900::kUnixMax; u += 3155693U) {
    const auto x = static_cast<std::uint32_t>(u);
    std::uint8_t want[7];
    SimRx8900::image(x, want);
    CHECK(Rx8900::encode(x, r));
    CHECK(std::memcmp(r, want, 7) == 0);
    CHECK(Rx8900::decode(r, t));
    CHECK_EQ(t, x);
    ++samples;
  }
  CHECK(samples >= 1000);
}

struct RxBench {
  SimBus bus;
  Rx8900 rtc{bus};
  RxBench() {
    bus.rv_fitted = false;
    bus.rx.fitted = true;
  }
  ~RxBench() { CHECK(!bus.rx.test_mode); }  // the manual: TEST must always be written as 0
  bool configure() {
    bool wrote = false;
    CHECK(rtc.ensure_config(Rx8900::kKeyBackup, wrote));
    return wrote;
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

void rx8900_first_power_up() {
  RxBench b;
  CHECK(b.rtc.present());
  CHECK(b.lost());  // whatever the undefined RAM byte says
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));  // VLF is set: the calendar holds nothing yet

  CHECK(b.configure());
  CHECK_EQ(b.bus.rx.ext, 0x02);      // no timer, no test mode
  CHECK_EQ(b.bus.rx.ctrl, 0x40);     // compensation every 2 s, no interrupts
  CHECK_EQ(b.bus.rx.backup, 0x08);   // supply detector off
  CHECK_EQ(b.bus.rx.flag & 0x03U, 0U);

  // The calendar counts again, from 2000-01-01, so the Key can measure its
  // time asleep ...
  CHECK_EQ(b.time(), Rx8900::kUnixMin);
  b.bus.rx.advance(75U);
  CHECK_EQ(b.time(), Rx8900::kUnixMin + 75U);
  // ... but nobody has set the time, so it still counts as lost.
  CHECK(b.lost());
}

// Left on, the chip's supply detector joins VDD and VBAT except for one look
// a second, so the backup can empty into a supply that goes away quickly. On
// the Dock the switch is opened as well: the CR2032 must never be charged.
void rx8900_backup_setting_per_board() {
  CHECK_EQ(Rx8900::kKeyBackup, 0x08U);
  CHECK_EQ(Rx8900::kDockBackup, 0x0CU);
  RxBench b;
  bool wrote = false;
  CHECK(b.rtc.ensure_config(Rx8900::kDockBackup, wrote));
  CHECK_EQ(b.bus.rx.backup, 0x0C);
  CHECK(b.rtc.ensure_config(Rx8900::kDockBackup, wrote));
  CHECK(!wrote);
  // A chip that comes from the other board is put right.
  CHECK(b.rtc.ensure_config(Rx8900::kKeyBackup, wrote));
  CHECK(wrote);
  CHECK_EQ(b.bus.rx.backup, 0x08);
}

void rx8900_reboot_leaves_a_running_clock_alone() {
  RxBench b;
  CHECK(b.configure());
  b.bus.rx.advance(40U);

  // The MCU restarts (AAA swap) while the clock ran on: nothing is written,
  // and a calendar that was never set is not started over.
  int writes = b.bus.rx.writes;
  CHECK(!b.configure());
  CHECK_EQ(b.bus.rx.writes, writes);
  CHECK_EQ(b.time(), Rx8900::kUnixMin + 40U);
  CHECK(b.lost());

  // The same with the time set.
  CHECK(b.rtc.set_unix(kDec19));
  CHECK(!b.lost());
  CHECK_EQ(b.time(), kDec19);
  b.bus.rx.advance(3600U);
  writes = b.bus.rx.writes;
  CHECK(!b.configure());
  CHECK_EQ(b.bus.rx.writes, writes);
  CHECK_EQ(b.time(), kDec19 + 3600U);
  CHECK(!b.lost());
}

void rx8900_power_loss_is_remembered_until_the_time_is_set() {
  RxBench b;
  CHECK(b.configure());
  CHECK(b.rtc.set_unix(kDec19));
  CHECK(!b.lost());

  b.bus.rx.power_on_reset();  // the backup ran out
  CHECK(b.lost());
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));
  CHECK(b.configure());
  CHECK_EQ(b.bus.rx.backup, 0x08);
  CHECK_EQ(b.time(), Rx8900::kUnixMin);
  CHECK(b.lost());  // still, after the restart and however often the MCU boots
  CHECK(!b.configure());
  CHECK(b.lost());

  CHECK(b.rtc.set_unix(kDec19 + 500U));
  CHECK(!b.lost());
  CHECK_EQ(b.time(), kDec19 + 500U);
}

void rx8900_low_supply_flag_stops_the_time_being_used() {
  RxBench b;
  CHECK(b.configure());
  CHECK(b.rtc.set_unix(kDec19));

  // The supply dipped under 1.6 V: the date still looks fine, but the chip
  // says it may have stopped counting.
  b.bus.rx.flag |= 0x02U;
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));
  CHECK(b.lost());
  CHECK(b.configure());
  CHECK_EQ(b.time(), Rx8900::kUnixMin);
  CHECK(b.lost());
}

void rx8900_low_voltage_warning_keeps_the_time() {
  // Under 1.95 V only the temperature compensation stops (VDET). The clock
  // counted on, so the time stays good.
  RxBench b;
  CHECK(b.configure());
  CHECK(b.rtc.set_unix(kDec19));
  b.bus.rx.flag |= 0x01U;
  CHECK(!b.lost());
  CHECK(!b.configure());
  CHECK_EQ(b.time(), kDec19);
  // The flag stays readable until the time is set again.
  CHECK_EQ(b.bus.rx.flag & 0x01U, 0x01U);
  CHECK(b.rtc.set_unix(kDec19 + 9U));
  CHECK_EQ(b.bus.rx.flag & 0x01U, 0U);
}

// A supply that rises too fast or too slowly may not reset the chip (the
// manual wants 1 to 10 ms per volt). Then VLF can read 0 over registers that
// hold anything. The mark in the RAM byte catches that.
void rx8900_power_up_without_a_reset() {
  RxBench b;
  b.bus.rx.flag = 0;
  b.bus.rx.ram = 0x3C;
  b.bus.rx.has_date = true;  // even with a date that looks right
  b.bus.rx.unix = kDec19;
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));
  CHECK(b.lost());
  CHECK(b.configure());
  CHECK_EQ(b.time(), Rx8900::kUnixMin);
  CHECK(b.lost());
}

void rx8900_registers_without_a_date() {
  RxBench b;
  CHECK(b.configure());
  CHECK(b.rtc.set_unix(kDec19));
  b.bus.rx.has_date = false;  // VLF clear and the mark in place, but no date in the registers
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));
  // The next boot treats it like a power loss.
  CHECK(b.configure());
  CHECK_EQ(b.time(), Rx8900::kUnixMin);
  CHECK(b.lost());
}

// After the supply comes on, the oscillator takes up to 3 s to start, and
// VLF can't be cleared before that.
void rx8900_oscillator_still_starting() {
  RxBench b;
  b.bus.rx.oscillating = false;
  bool wrote = false;
  std::uint32_t t = 0;
  CHECK(!b.rtc.ensure_config(Rx8900::kKeyBackup, wrote));
  CHECK(!b.rtc.read_unix(t));
  CHECK(b.lost());
  CHECK(!b.rtc.set_unix(kDec19));
  CHECK(b.lost());
  b.bus.rx.oscillating = true;
  CHECK(b.configure());
  CHECK_EQ(b.time(), Rx8900::kUnixMin);
  CHECK(b.lost());
}

void rx8900_settings_are_put_back() {
  RxBench b;
  CHECK(b.configure());
  CHECK(b.rtc.set_unix(kDec19));
  b.bus.rx.ext = 0x5BU;      // WADA, timer on, FSEL and TSEL changed
  b.bus.rx.ctrl = 0xF8U;     // all interrupts on, compensation every 30 s
  b.bus.rx.backup = 0x00U;   // supply detector on
  CHECK(b.configure());
  CHECK_EQ(b.bus.rx.ext, 0x02);
  CHECK_EQ(b.bus.rx.ctrl, 0x40);
  CHECK_EQ(b.bus.rx.backup, 0x08);
  // The time is not touched by that.
  CHECK_EQ(b.time(), kDec19);
  CHECK(!b.lost());
}

void rx8900_time_is_read_in_one_transfer() {
  RxBench b;
  CHECK(b.configure());
  CHECK(b.rtc.set_unix(1798761599U));  // 2026-12-31 23:59:59
  // The clock moves on a second after every transfer. Registers fetched one
  // by one would mix the old year with the new one.
  b.bus.rx.tick_per_transfer = 1U;
  const int reads = b.bus.rx.time_reads;
  CHECK_EQ(b.time(), 1798761599U);
  CHECK_EQ(b.time(), 1798761600U);  // 2027-01-01 00:00:00
  CHECK_EQ(b.bus.rx.time_reads, reads + 2);
}

void rx8900_a_set_time_starts_a_full_second() {
  RxBench b;
  CHECK(b.configure());
  b.bus.rx.advance_ms(900U);  // the old second is nearly over
  CHECK(b.rtc.set_unix(kDec19));
  b.bus.rx.advance_ms(999U);
  CHECK_EQ(b.time(), kDec19);
  b.bus.rx.advance_ms(1U);
  CHECK_EQ(b.time(), kDec19 + 1U);
}

void rx8900_set_time_limits() {
  RxBench b;
  CHECK(b.configure());
  const int writes = b.bus.rx.writes;
  CHECK(!b.rtc.set_unix(Rx8900::kUnixMin - 1U));  // 1999
  CHECK(!b.rtc.set_unix(Rx8900::kUnixMax + 1U));  // 2100
  CHECK(!b.rtc.set_unix(0U));
  CHECK_EQ(b.bus.rx.writes, writes);
  CHECK(b.lost());
  CHECK(b.rtc.set_unix(Rx8900::kUnixMax));
  CHECK_EQ(b.time(), Rx8900::kUnixMax);
  CHECK(!b.lost());
}

// Chips of this family do not answer for about 61 us now and then (known from
// the RV-8803; Linux repeats the transfer). One missed answer must not lock
// the Key.
void rx8900_a_missed_answer_is_repeated() {
  RxBench b;
  b.bus.rx.nacks = 2;
  CHECK(b.rtc.present());
  b.bus.rx.nacks = 2;
  CHECK(b.configure());
  b.bus.rx.nacks = 2;
  CHECK(b.rtc.set_unix(kDec19));
  b.bus.rx.nacks = 2;
  CHECK_EQ(b.time(), kDec19);
  b.bus.rx.nacks = 2;
  CHECK(!b.lost());
  // The tries together take longer than the 61 us.
  b.bus.slept_us = 0;
  b.bus.rx.nacks = 2;
  CHECK_EQ(b.time(), kDec19);
  CHECK(b.bus.slept_us > 61U);
  // A chip that stays away is not waited for forever.
  b.bus.rx.nacks = 1000;
  std::uint32_t t = 0;
  CHECK(!b.rtc.read_unix(t));
  CHECK(b.bus.rx.nacks >= 990);
}

void rx8900_temperature() {
  CHECK_EQ(Rx8900::celsius(134U), 25);
  CHECK_EQ(Rx8900::celsius(94U), 0);
  CHECK_EQ(Rx8900::celsius(29U), -40);
  CHECK_EQ(Rx8900::celsius(230U), 85);
}

void rx8900_not_fitted() {
  RxBench b;
  b.bus.rx.fitted = false;
  bool flag = false;
  std::uint32_t t = 0;
  CHECK(!b.rtc.present());
  CHECK(!b.rtc.read_unix(t));
  CHECK(!b.rtc.set_unix(kDec19));
  CHECK(!b.rtc.power_lost(flag));
  CHECK(!b.rtc.ensure_config(Rx8900::kKeyBackup, flag));
}

// The timer pulls INT LOW for 7.8 ms at the end of the count, like the
// RV-3028, but then it counts again until it is stopped.
void rx8900_wake_timer_pulses_int_after_the_time() {
  RxBench b;
  bool fired = true;
  CHECK(b.configure());
  CHECK(b.rtc.wake_timer_start(10U));
  b.bus.rx.advance(9U);
  CHECK_EQ(b.bus.rx.int_pulses, 0);
  CHECK(b.rtc.wake_timer_fired(fired) && !fired);
  b.bus.rx.advance(1U);
  CHECK_EQ(b.bus.rx.int_pulses, 1);
  CHECK(b.rtc.wake_timer_fired(fired) && fired);
  b.bus.rx.advance(10U);
  CHECK_EQ(b.bus.rx.int_pulses, 2);
  CHECK(b.rtc.wake_timer_stop());
  CHECK(b.rtc.wake_timer_fired(fired) && !fired);
  b.bus.rx.advance(600U);
  CHECK_EQ(b.bus.rx.int_pulses, 2);
}

void rx8900_wake_timer_started_again_counts_from_the_start() {
  RxBench b;
  bool fired = true;
  CHECK(b.configure());
  CHECK(b.rtc.wake_timer_start(10U));
  b.bus.rx.advance(6U);
  CHECK(b.rtc.wake_timer_start(10U));
  b.bus.rx.advance(9U);
  CHECK_EQ(b.bus.rx.int_pulses, 0);
  b.bus.rx.advance(1U);
  CHECK_EQ(b.bus.rx.int_pulses, 1);
  // A start after it fired clears the old flag first. Now the full 12 bits.
  CHECK(b.rtc.wake_timer_start(Rx8900::kWakeTimerMaxS));  // 4095 s
  CHECK(b.rtc.wake_timer_fired(fired) && !fired);
  b.bus.rx.advance(4094U);
  CHECK_EQ(b.bus.rx.int_pulses, 1);
  b.bus.rx.advance(1U);
  CHECK_EQ(b.bus.rx.int_pulses, 2);
}

void rx8900_wake_timer_leaves_the_clock_alone() {
  RxBench b;
  CHECK(b.configure());
  CHECK(b.rtc.set_unix(kDec19));
  b.bus.rx.flag |= 0x01U;  // the low-voltage warning survives as well
  CHECK(b.rtc.wake_timer_start(20U));
  b.bus.rx.advance(20U);
  CHECK(b.rtc.wake_timer_stop());
  CHECK_EQ(b.time(), kDec19 + 20U);
  CHECK(!b.lost());
  CHECK_EQ(b.bus.rx.flag & 0x01U, 0x01U);
  // After a stop the chip is as the boot check wants it: nothing to write.
  CHECK(!b.configure());

  // "Power was lost" survives too: it is what stops TOTP codes from a clock
  // nobody has set.
  b.bus.rx.flag |= 0x02U;
  CHECK(b.rtc.wake_timer_start(5U));
  CHECK(b.rtc.wake_timer_stop());
  CHECK(b.lost());
}

void rx8900_setting_the_time_keeps_the_wake_timer() {
  RxBench b;
  CHECK(b.configure());
  CHECK(b.rtc.wake_timer_start(10U));
  CHECK(b.rtc.set_unix(kDec19));
  b.bus.rx.advance(10U);
  CHECK_EQ(b.bus.rx.int_pulses, 1);
}

void rx8900_wake_timer_is_off_after_a_reboot() {
  RxBench b;
  CHECK(b.configure());
  CHECK(b.rtc.wake_timer_start(10U));
  CHECK(b.configure());  // the MCU restarted while the timer ran
  b.bus.rx.advance(600U);
  CHECK_EQ(b.bus.rx.int_pulses, 0);
}

void rx8900_wake_timer_limits() {
  RxBench b;
  bool fired = false;
  CHECK(b.configure());
  const int writes = b.bus.rx.writes;
  CHECK(!b.rtc.wake_timer_start(0U));
  CHECK(!b.rtc.wake_timer_start(Rx8900::kWakeTimerMaxS + 1U));
  CHECK_EQ(b.bus.rx.writes, writes);  // refused without touching the chip
  b.bus.rx.fitted = false;
  CHECK(!b.rtc.wake_timer_start(5U));
  CHECK(!b.rtc.wake_timer_stop());
  CHECK(!b.rtc.wake_timer_fired(fired));
}

void test_rx8900() {
  rx8900_calendar_maths();
  rx8900_first_power_up();
  rx8900_backup_setting_per_board();
  rx8900_reboot_leaves_a_running_clock_alone();
  rx8900_power_loss_is_remembered_until_the_time_is_set();
  rx8900_low_supply_flag_stops_the_time_being_used();
  rx8900_low_voltage_warning_keeps_the_time();
  rx8900_power_up_without_a_reset();
  rx8900_registers_without_a_date();
  rx8900_oscillator_still_starting();
  rx8900_settings_are_put_back();
  rx8900_time_is_read_in_one_transfer();
  rx8900_a_set_time_starts_a_full_second();
  rx8900_set_time_limits();
  rx8900_a_missed_answer_is_repeated();
  rx8900_temperature();
  rx8900_not_fitted();
  rx8900_wake_timer_pulses_int_after_the_time();
  rx8900_wake_timer_started_again_counts_from_the_start();
  rx8900_wake_timer_leaves_the_clock_alone();
  rx8900_setting_the_time_keeps_the_wake_timer();
  rx8900_wake_timer_is_off_after_a_reboot();
  rx8900_wake_timer_limits();
}

// ------------------------------------------------------------------ RtcChip (whichever clock is fitted)
void rtc_chip_finds_the_rv3028() {
  SimBus bus;  // RV-3028 at 0x52, nothing at 0x32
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
  CHECK_EQ(bus.rx.writes, 0);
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

void rtc_chip_finds_the_rx8900() {
  for (const RtcChip::Board board : {RtcChip::Board::kKey, RtcChip::Board::kDock}) {
    SimBus bus;
    bus.rv_fitted = false;
    bus.rx.fitted = true;
    RtcChip rtc(bus, board);
    bool wrote = false;
    CHECK(rtc.begin(wrote));
    CHECK(wrote);
    CHECK(rtc.kind() == RtcChip::Kind::kRx8900);
    CHECK(std::strcmp(RtcChip::name(rtc.kind()), "RX8900") == 0);
    CHECK_EQ(bus.rx.backup, board == RtcChip::Board::kKey ? 0x08 : 0x0C);
    CHECK(rtc.begin(wrote));
    CHECK(!wrote);

    // Same meaning as on the RV-3028: seconds count, but the time is "lost"
    // until it is set.
    std::uint32_t t = 0;
    bool lost = false;
    CHECK(rtc.read_unix(t));
    CHECK_EQ(t, Rx8900::kUnixMin);
    CHECK(rtc.power_lost(lost) && lost);
    CHECK(rtc.set_unix(kDec19));
    CHECK(rtc.power_lost(lost) && !lost);
    bus.rx.advance(9U);
    CHECK(rtc.read_unix(t));
    CHECK_EQ(t, kDec19 + 9U);
    // Its clock output is tied off on every board.
    const int writes = bus.rx.writes;
    CHECK(!rtc.set_clkout(true));
    CHECK(rtc.set_clkout(false));
    CHECK_EQ(bus.rx.writes, writes);
  }
}

void rtc_chip_prefers_the_rv3028() {
  // Only one of the two is ever fitted on a board. If both answer, the
  // RV-3028 is the one used.
  SimBus bus;
  bus.rx.fitted = true;
  RtcChip rtc(bus, RtcChip::Board::kKey);
  bool wrote = false;
  CHECK(rtc.begin(wrote));
  CHECK(rtc.kind() == RtcChip::Kind::kRv3028);
  CHECK_EQ(bus.rx.writes, 0);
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
  // its settings then (the RX8900 forgets them with its supply).
  bus.rx.fitted = true;
  CHECK(rtc.read_unix(t));
  CHECK_EQ(t, Rx8900::kUnixMin);
  CHECK(rtc.kind() == RtcChip::Kind::kRx8900);
  CHECK_EQ(bus.rx.backup, 0x08);
  CHECK(rtc.power_lost(lost) && lost);
}

// The first battery: the firmware is up long before the RX8900's oscillator.
// The clock has to come good by itself, without another boot.
void rtc_chip_rx8900_comes_good_when_its_oscillator_runs() {
  SimBus bus;
  bus.rv_fitted = false;
  bus.rx.fitted = true;
  bus.rx.oscillating = false;
  RtcChip rtc(bus, RtcChip::Board::kKey);
  bool wrote = false, lost = false;
  std::uint32_t t = 0;
  CHECK(!rtc.begin(wrote));
  CHECK(!rtc.read_unix(t));
  bus.rx.oscillating = true;
  CHECK(rtc.read_unix(t));
  CHECK_EQ(t, Rx8900::kUnixMin);
  CHECK(rtc.power_lost(lost) && lost);
}

// Once it runs, a loss of supply is not papered over: reads fail until the
// next boot (or `rtc fix`), which is what locks the Key.
void rtc_chip_rx8900_that_lost_power_while_running_is_not_restarted() {
  SimBus bus;
  bus.rv_fitted = false;
  bus.rx.fitted = true;
  RtcChip rtc(bus, RtcChip::Board::kKey);
  bool wrote = false, lost = false;
  std::uint32_t t = 0;
  CHECK(rtc.begin(wrote));
  CHECK(rtc.set_unix(kDec19));
  bus.rx.power_on_reset();
  CHECK(!rtc.read_unix(t));
  CHECK(!rtc.read_unix(t));
  CHECK(rtc.power_lost(lost) && lost);
  CHECK(rtc.begin(wrote));
  CHECK(rtc.read_unix(t));
  CHECK_EQ(t, Rx8900::kUnixMin);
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
  CHECK_EQ(bus.rx.writes, 0);
}

void rtc_chip_wake_timer_on_the_rx8900() {
  SimBus bus;
  bus.rv_fitted = false;
  bus.rx.fitted = true;
  RtcChip rtc(bus, RtcChip::Board::kKey);
  bool wrote = false, fired = true;
  CHECK(rtc.begin(wrote));
  CHECK(rtc.wake_after(8U));
  bus.rx.advance(7U);
  CHECK_EQ(bus.rx.int_pulses, 0);
  CHECK(rtc.wake_fired(fired) && !fired);
  bus.rx.advance(1U);
  CHECK_EQ(bus.rx.int_pulses, 1);
  CHECK(rtc.wake_fired(fired) && fired);
  CHECK(rtc.wake_cancel());
  CHECK(rtc.wake_fired(fired) && !fired);
}

void rtc_chip_wake_timer_has_one_limit_for_both_chips() {
  CHECK_EQ(RtcChip::kWakeMaxS, 4095U);  // both count 12 bits
  for (const bool rv : {true, false}) {
    SimBus bus;
    bus.rv_fitted = rv;
    bus.rx.fitted = !rv;
    RtcChip rtc(bus, RtcChip::Board::kKey);
    CHECK(!rtc.wake_after(0U));
    CHECK(!rtc.wake_after(4096U));
    CHECK(rtc.wake_after(4095U));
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
  rtc_chip_wake_timer_on_the_rx8900();
  rtc_chip_wake_timer_has_one_limit_for_both_chips();
  rtc_chip_wake_timer_without_a_clock();
  rtc_chip_finds_the_rv3028();
  rtc_chip_on_the_dock_never_charges_the_coin_cell();
  rtc_chip_finds_the_rx8900();
  rtc_chip_prefers_the_rv3028();
  rtc_chip_without_a_clock();
  rtc_chip_rx8900_comes_good_when_its_oscillator_runs();
  rtc_chip_rx8900_that_lost_power_while_running_is_not_restarted();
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
  test_rx8900();
  test_rtc_chip();
  test_atecc();
  test_ssd1306();
  return check::finish("shared_test_drivers");
}
