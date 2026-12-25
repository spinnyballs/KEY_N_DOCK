// key_bringup: Rev A / modular-carrier Key (STM32L431) bring-up and self-test
// image. Console = SEGGER RTT over SWD (the Key has no USB or spare UART).
// Plan: docs/bringup_plan.md §4.1-4.5 and §6, IR modes:
// docs/ir_calibration_plan.md §4. Day-one use: docs/day_one_checklist.md.
//
// At reset it applies the same safe pin state as the product firmware, runs
// the self-test once and shows PASS/FAIL on the OLED and the RTT console.
// Then it waits for commands (type "help").
//
// Throwaway quality by design, but it never prints secrets. The normal image
// can't lock the ATECC608B: that one-way step (E4, spare chip first, decision
// R2) needs the image built with -DKND_ATECC_LOCK=ON and the chip's serial
// number typed in. Flash tests only touch page 127 and only when it is erased,
// unless "force" is given.

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "devices.hpp"
#include "knd/bringup/atecc_setup.hpp"
#include "knd/bringup/ir_cal.hpp"
#include "knd/bringup/shell.hpp"
#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/rtc_chip.hpp"
#include "knd/drivers/ssd1306.hpp"
#include "knd/hw_config.hpp"
#include "knd/ir_tuning.hpp"
#include "knd/protocols.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "knd/vault/comms_link.hpp"
#include "knd/vault/crypto.hpp"
#include "knd/vault/ir_link.hpp"
#include "knd/vault/oled_port.hpp"
#include "regs.hpp"
#include "rtt.hpp"
#include "stm32l431_hal.hpp"

namespace {
using namespace knd;
using bringup::Args;
using stm32::SysTickClock;

stm32::Gpio g_gpio;
SysTickClock g_clock;
stm32::Flash g_flash;
stm32::Trng g_trng;
stm32::Battery g_batt;
stm32::I2c g_i2c(stm32::I2c::Instance::kI2c1);
stm32::I2c g_i2c2(stm32::I2c::Instance::kI2c2);  // the OLED's own bus (JP_OI2C on the I2C2 side)
// U11: the RV-3028 (0x52) or the RX8900 adapter board on its pads (0x32).
drv::RtcChip g_rtc(g_i2c, drv::RtcChip::Board::kKey);
using RtcKind = drv::RtcChip::Kind;
constexpr const char* kNoRtc = "no clock chip at 0x52 (RV-3028) or 0x32 (RX8900 adapter)";
// OLED supply (Q_OLED on PB0) and bus (JP_OI2C): found on I2C1 or I2C2.
vault::OledPort g_oled_port({g_gpio, g_clock, g_i2c, g_i2c2});
drv::Ssd1306 g_oled(g_oled_port);
drv::Atecc608 g_atecc(g_i2c);
stm32::UsartTx* g_comms_uart = nullptr;
vault::CommsLink* g_comms = nullptr;
stm32::IrPort* g_ir = nullptr;
std::uint32_t g_ir_baud = hw::kOpticalIrBaud;

constexpr std::uint32_t kScratchPage = 127U;  // last page of bank B
constexpr std::uint32_t kScratchAddr = hw::kFlashBaseAddr + kScratchPage * hw::kFlashPageBytes;

void out(const char* line) { rtt::printf("%s\r\n", line); }
#define OUTF(...)                                  \
  do {                                             \
    char _l[128];                                  \
    std::snprintf(_l, sizeof(_l), __VA_ARGS__);    \
    out(_l);                                       \
  } while (0)

std::uint32_t now_ms() { return g_clock.now_ms(); }
bool pressed(hal::PinId p) { return !g_gpio.read(p); }
bool docked() { return !g_gpio.read(board::kHallDockN); }
// Any byte from the host stops a running loop.
bool host_abort() { return rtt::read_byte() >= 0; }

const char* oled_bus_text() {
  switch (g_oled_port.bus()) {
    case vault::OledPort::Bus::kShared: return "I2C1 (shared, PB6/PB7)";
    case vault::OledPort::Bus::kOwn:    return "I2C2 (own, PB13/PB14)";
    case vault::OledPort::Bus::kNone:   break;
  }
  return "no bus";
}

// Supply on, find the module on either bus, run the panel init.
bool oled_start() { return g_oled_port.power_on() && g_oled.init(); }

void oled_lines(const char* l1, const char* l2) {
  drv::TextCanvas c;
  c.clear();
  c.text(0, 8, l1, 2);
  c.text(0, 40, l2, l2 != nullptr && std::strlen(l2) <= 10U ? 2U : 1U);
  (void)g_oled.show(c.frame());
}

// ------------------------------------------------------------------ checks
bool rtc_config_ok(std::uint8_t& backup, std::uint8_t& clkout) {
  return g_i2c.read_reg(drv::Rv3028::kAddr, drv::Rv3028::kRegEeBackup, &backup, 1U) &&
         g_i2c.read_reg(drv::Rv3028::kAddr, drv::Rv3028::kRegEeClkout, &clkout, 1U) &&
         drv::Rv3028::backup_value(backup, drv::Rv3028::kKeyConfig) == backup &&
         drv::Rv3028::clkout_value(clkout, drv::Rv3028::kKeyConfig) == clkout;
}

bool flash_scratch_blank() {
  std::uint8_t b[64];
  for (std::uint32_t off = 0; off < hw::kFlashPageBytes; off += sizeof(b)) {
    g_flash.read(kScratchAddr + off, b, sizeof(b));
    for (auto x : b) {
      if (x != 0xFFU) return false;
    }
  }
  return true;
}

// Erase, program 256 double-words, verify, erase again. Reports times (V8).
bool flash_test(std::uint32_t& erase_us, std::uint32_t& prog_us) {
  std::uint32_t t0 = now_ms();
  if (!g_flash.erase_page(kScratchPage)) return false;
  erase_us = (now_ms() - t0) * 1000U;
  t0 = now_ms();
  for (std::uint32_t i = 0; i < hw::kFlashPageBytes / 8U; ++i) {
    const std::uint64_t v = 0xA5A5000000000000ULL | (static_cast<std::uint64_t>(i) * 0x01010101ULL);
    if (!g_flash.program_dword(kScratchAddr + i * 8U, v)) return false;
  }
  prog_us = (now_ms() - t0) * 1000U / (hw::kFlashPageBytes / 8U);
  bool ok = true; //can't just use true?
  for (std::uint32_t i = 0; i < hw::kFlashPageBytes / 8U; ++i) {
    std::uint8_t b[8];
    g_flash.read(kScratchAddr + i * 8U, b, 8U);
    std::uint64_t v = 0;
    for (int k = 7; k >= 0; --k) v = (v << 8) | b[k];
    ok = ok && v == (0xA5A5000000000000ULL | (static_cast<std::uint64_t>(i) * 0x01010101ULL));
  }
  return g_flash.erase_page(kScratchPage) && ok;
}

bool selftest() {
  bringup::SelfTest t(out);
  char d[64];

  const std::uint32_t id = stm32::dev_id();
  std::snprintf(d, sizeof(d), "DEV_ID 0x%03lx (want 0x435)", static_cast<unsigned long>(id));
  t.result("mcu", id == 0x435U, d);

  const std::uint16_t aaa = g_batt.aaa_millivolts();
  const std::uint16_t vdda = g_batt.vdda_millivolts();
  std::snprintf(d, sizeof(d), "VDDA %u mV (3200..3400)", vdda);
  t.result("vdda", vdda >= 3200U && vdda <= 3400U, d);
  if (aaa < 300U) {
    t.skip("aaa", "no cell (USB power?)");
  } else {
    std::snprintf(d, sizeof(d), "%u mV (800..1650)", aaa);
    t.result("aaa", aaa >= 800U && aaa <= 1650U, d);
  }

  std::uint8_t r1[32], r2[32];
  const bool trng = g_trng.fill(r1, 32) && g_trng.fill(r2, 32) && std::memcmp(r1, r2, 32) != 0;
  crypto::wipe(r1, 32);
  crypto::wipe(r2, 32);
  t.result("trng", trng, trng ? "2 blocks differ" : "seed/clock error");

  bool wrote = false;
  bool rtc_ok = g_rtc.begin(wrote);
  // An RX8900 that just got its supply takes up to 3 s to start its oscillator.
  for (int i = 0; i < 35 && !rtc_ok && g_rtc.kind() == RtcKind::kRx8900; ++i) {
    g_clock.delay_ms(100U);
    rtc_ok = g_rtc.begin(wrote);
  }
  if (g_rtc.kind() == RtcKind::kRx8900) {
    std::uint8_t c[3] = {}, bk = 0;
    rtc_ok = rtc_ok && g_i2c.read_reg(drv::Rx8900::kAddr, drv::Rx8900::kRegExtension, c, sizeof(c)) &&
             g_i2c.read_reg(drv::Rx8900::kAddr, drv::Rx8900::kRegBackup, &bk, 1U);
    std::snprintf(d, sizeof(d), "RX8900: ext 0x%02x ctrl 0x%02x backup 0x%02x%s", c[0], c[2], bk,
                  wrote ? " (written now)" : "");
    t.result("rtc_cfg", rtc_ok, rtc_ok ? d : "RX8900 at 0x32 does not take its settings");
  } else if (g_rtc.kind() == RtcKind::kRv3028) {
    std::uint8_t bk = 0, ck = 0;
    rtc_ok = rtc_ok && rtc_config_ok(bk, ck);
    std::snprintf(d, sizeof(d), "RV-3028: EE backup 0x%02x clkout 0x%02x%s", bk, ck, wrote ? " (written now)" : "");
    t.result("rtc_cfg", rtc_ok, rtc_ok ? d : "RV-3028 at 0x52: EEPROM wrong");
  } else {
    t.result("rtc_cfg", false, kNoRtc);
  }
  std::uint32_t a = 0, b = 0;
  bool tick = g_rtc.read_unix(a);
  g_clock.delay_ms(1100U);
  tick = tick && g_rtc.read_unix(b) && (b - a == 1U || b - a == 2U);
  t.result("rtc_tick", tick, tick ? "counts seconds" : "seconds counter not running");

  std::uint8_t rev[4] = {}, sn[9] = {};
  const bool se = g_atecc.wake() && g_atecc.info(rev) && g_atecc.serial_number(sn);
  std::uint8_t cfg[32] = {};
  const bool lock_read = se && g_atecc.read_config32(2, cfg);
  (void)g_atecc.sleep();
  std::snprintf(d, sizeof(d), "rev %02x%02x%02x%02x sn %02x%02x.. cfg %s", rev[0], rev[1], rev[2], rev[3], sn[0],
                sn[1], !lock_read ? "?" : (cfg[23] == 0x55U ? "UNLOCKED" : "LOCKED"));
  t.result("atecc", se && sn[0] == 0x01U && sn[1] == 0x23U, se ? d : "no wake response at 0x60");

  const bool oled = oled_start();
  if (oled) oled_lines("SELFTEST", "RUNNING");
  std::snprintf(d, sizeof(d), "0x3C ok on %s", oled_bus_text());
  t.result("oled", oled, oled ? d : "no ACK at 0x3C on I2C1 or I2C2 (module? pin order? JP_OI2C? Q_OLED?)");

  const bool stuck = pressed(board::kBtnUp) || pressed(board::kBtnSel) || pressed(board::kBtnDn);
  t.result("buttons", !stuck, stuck ? "a button reads pressed: hold none during selftest" : "all released");

  // Invariant 2 / 3 at rest: rails off, PA9 low.
  const bool safe = !g_gpio.read(board::kCommsEn) && !g_gpio.read(board::kUsbEn) && !g_gpio.read(board::kVaultTx);
  t.result("comms_off", safe, "COMMS_EN, USB_EN, PA9 all LOW");

  std::snprintf(d, sizeof(d), "Hall reads %s", docked() ? "DOCKED (magnet present)" : "not docked");
  t.result("hall", true, d);

  if (flash_scratch_blank()) {
    std::uint32_t e = 0, p = 0;
    const bool f = flash_test(e, p);
    std::snprintf(d, sizeof(d), "page %lu erase ~%lu us, %lu us/dword", static_cast<unsigned long>(kScratchPage),
                  static_cast<unsigned long>(e), static_cast<unsigned long>(p));
    t.result("flash", f, f ? d : "erase/program/verify failed");
  } else {
    t.skip("flash", "page 127 holds vault data (use: flash test force)");
  }
  std::snprintf(d, sizeof(d), "%lu since boot", static_cast<unsigned long>(stm32::Flash::ecc_errors()));
  t.result("flash_ecc", stm32::Flash::ecc_errors() == 0U, d);

  const bool all = t.summary();
  if (oled) {
    if (all) {
      oled_lines("SELFTEST", "PASS");
    } else {
      std::snprintf(d, sizeof(d), "%u FAILED", static_cast<unsigned>(t.failed()));
      oled_lines("SELFTEST", d);
    }
  }
  g_gpio.write(board::kVaultLedN, !all);  // LED on = all passed
  return all;
}

// ------------------------------------------------------------------ commands
void c_selftest(const Args&) { (void)selftest(); }

void c_info(const Args&) {
  const auto* uid = reinterpret_cast<const volatile std::uint32_t*>(static_cast<std::uintptr_t>(0x1FFF7590U));
  OUTF("KEY_N_DOCK key_bringup  DEV_ID 0x%03lx  UID %08lx%08lx%08lx", static_cast<unsigned long>(stm32::dev_id()),
       static_cast<unsigned long>(uid[2]), static_cast<unsigned long>(uid[1]), static_cast<unsigned long>(uid[0]));
  OUTF("core %lu Hz, uptime %lu ms, flash ECC errors %lu", static_cast<unsigned long>(stm32::kCoreHz),
       static_cast<unsigned long>(now_ms()), static_cast<unsigned long>(stm32::Flash::ecc_errors()));
}

void c_led(const Args& a) {
  std::uint32_t v = 1;
  (void)a.u32(1, v);
  g_gpio.write(board::kVaultLedN, v == 0U);  // active LOW
  out("OK");
}

void c_btn(const Args& a) {
  std::uint32_t s = 10;
  (void)a.u32(1, s);
  OUTF("press buttons for %lu s (any key stops)", static_cast<unsigned long>(s));
  int last = -1;
  const std::uint32_t t0 = now_ms();
  while (now_ms() - t0 < s * 1000U && !host_abort()) {
    const int st = (pressed(board::kBtnUp) ? 1 : 0) | (pressed(board::kBtnSel) ? 2 : 0) |
                   (pressed(board::kBtnDn) ? 4 : 0) | (docked() ? 8 : 0);
    if (st != last) {
      OUTF("UP %d  ENTER %d  DOWN %d  HALL %s", st & 1, (st >> 1) & 1, (st >> 2) & 1, (st & 8) ? "docked" : "-");
      last = st;
    }
  }
}

void c_adc(const Args&) {
  const std::uint16_t aaa = g_batt.aaa_millivolts();
  OUTF("AAA %u mV  VDDA %u mV  (flash writes need >= 1050 mV)", aaa, g_batt.vdda_millivolts());
}

int i2c_scan(drv::II2c& bus) {
  int n = 0;
  for (std::uint8_t addr = 0x08; addr < 0x78; ++addr) {
    if (bus.probe(addr)) {
      const char* what = addr == 0x3C   ? "SSD1306 OLED"
                         : addr == 0x52 ? "RV-3028 RTC"
                         : addr == 0x32 ? "RX8900 RTC (adapter board)"
                         : addr == 0x60 ? "ATECC608B"
                                        : "?";
      OUTF("  0x%02x  %s", addr, what);
      ++n;
    }
  }
  return n;
}

void c_i2c(const Args&) {
  // An unpowered OLED on the shared bus can hold SDA/SCL down (V12): say so,
  // because the scan then shows what the bus looks like in that state.
  if (!g_oled_port.powered()) out("note: OLED supply is off (oled pwr 1 switches it on)");
  g_i2c.recover();
  g_i2c.init();
  (void)g_atecc.wake();  // the ATECC608B only ACKs when awake
  out("I2C1 (PB6/PB7):");
  int n = i2c_scan(g_i2c);
  (void)g_atecc.sleep();
  if (g_oled_port.bus() == vault::OledPort::Bus::kOwn) {
    out("I2C2 (PB13/PB14, OLED only):");
    n += i2c_scan(g_i2c2);
  }
  OUTF("%d device(s); expect 0x3C, 0x60 and the clock at 0x52 (RV-3028) or 0x32 (RX8900 adapter)", n);
  out("(0x3C shows on I2C2 with the JP_OI2C shunts on that side)");
}

// Set by `rtc alarm <s>`: the next `stop2` also wakes on the clock chip's INT
// pin (PC13). The product image has board::kRtcAlarmWake for this, which is
// off.
bool g_alarm_wake = false;

// INT is open-drain and the adapter has no pull-up, so PC13 gets the STM32's
// own for as long as an alarm is set. Without it the pulse can't be seen on
// the pin while the Key is awake.
void set_alarm_wake(bool on) {
  g_alarm_wake = on;
  g_gpio.configure(board::kRtcIntN, on ? hal::PinMode::kInputPullUp : hal::PinMode::kAnalog);
}

// Clock alarm wake (bring-up 3.6). The chip's INT pin has to be wired to PC13
// by hand first (the adapter has a hole for it): the carrier does not connect
// it.
void rtc_alarm(const Args& a) {
  if (!a.has(2)) {
    bool fired = false;
    if (!g_rtc.wake_fired(fired)) {
      out(g_rtc.kind() == RtcKind::kNone ? kNoRtc : "ERR");
      return;
    }
    // A look at the pin itself: pull-up on, read, back to what it was. HIGH is
    // also what an unwired pin reads, and what it reads after the alarm: both
    // chips only pulse INT for 7.8 ms, too short to see here.
    g_gpio.configure(board::kRtcIntN, hal::PinMode::kInputPullUp);
    g_clock.delay_ms(2U);
    const bool low = !g_gpio.read(board::kRtcIntN);
    set_alarm_wake(g_alarm_wake);
    OUTF("alarm fired %d  PC13 (INT) reads %s  wake on PC13 at the next stop2: %s", fired ? 1 : 0, low ? "LOW" : "HIGH",
         g_alarm_wake ? "yes" : "no");
    return;
  }
  std::uint32_t sec = 0;
  if (!a.u32(2, sec) || sec > drv::RtcChip::kWakeMaxS) {
    out("ERR rtc alarm <seconds 1..4095>, rtc alarm 0 = cancel, rtc alarm = state");
    return;
  }
  if (sec == 0U) {
    set_alarm_wake(false);
    out(g_rtc.wake_cancel() ? "OK alarm cancelled" : g_rtc.kind() == RtcKind::kNone ? kNoRtc : "ERR");
    return;
  }
  if (!g_rtc.wake_after(sec)) {
    out(g_rtc.kind() == RtcKind::kNone ? kNoRtc : "ERR");
    return;
  }
  set_alarm_wake(true);
  OUTF("OK INT goes LOW for 7.8 ms %s %lu s. Type stop2 now: this time it also wakes on PC13.",
       g_rtc.kind() == RtcKind::kRx8900 ? "every" : "in", static_cast<unsigned long>(sec));
}

void c_rtc(const Args& a) {
  if (a.is(1, "alarm")) {
    rtc_alarm(a);
    return;
  }
  if (a.is(1, "set")) {
    std::uint32_t t = 0;
    if (!a.u32(2, t)) {
      out("ERR rtc set <unix seconds>");
      return;
    }
    out(g_rtc.set_unix(t) ? "OK"
        : g_rtc.kind() == RtcKind::kRx8900 ? "ERR (the RX8900 takes 946684800..4102444799, years 2000-2099)"
                                           : "ERR");
    return;
  }
  if (a.is(1, "fix")) {
    bool wrote = false;
    const bool ok = g_rtc.begin(wrote);
    if (!ok) {
      out(g_rtc.kind() == RtcKind::kNone ? kNoRtc : "ERR");
    } else if (g_rtc.kind() == RtcKind::kRx8900) {
      out(wrote ? "OK RX8900 settings written (supply detector off, timer off; calendar restarted if it was lost)"
                : "OK already correct");
    } else {
      out(wrote ? "OK EEPROM written (BSM level, TCE on 3k, CLKOUT off)" : "OK already correct");
    }
    return;
  }
  if (a.is(1, "clkout")) {
    // Not stored: back to off at the RV-3028's next power-up or at 00:00. For
    // bring-up R2 and for scoping PC14. The RX8900's output is tied off.
    std::uint32_t v = 0;
    if (!a.u32(2, v)) {
      out("ERR rtc clkout <0|1>");
      return;
    }
    if (!g_rtc.set_clkout(v != 0U)) {
      out(g_rtc.kind() == RtcKind::kNone      ? kNoRtc
          : g_rtc.kind() == RtcKind::kRx8900 ? "ERR the RX8900's clock output is tied off on the adapter"
                                             : "ERR");
    } else if (v == 0U) {
      out("OK CLKOUT off");
    } else {
      out("OK CLKOUT on, 32.768 kHz on PC14 (adds ~1.6 uA; not stored)");
    }
    return;
  }
  std::uint32_t t = 0;
  bool lost = true;
  const bool time_ok = g_rtc.read_unix(t);  // also looks for the chip
  if (g_rtc.kind() == RtcKind::kRx8900) {
    std::uint8_t r[16] = {}, x[2] = {};  // x: temperature, backup function
    if (!g_i2c.read_reg(drv::Rx8900::kAddr, drv::Rx8900::kRegSeconds, r, sizeof(r)) ||
        !g_i2c.read_reg(drv::Rx8900::kAddr, drv::Rx8900::kRegTemp, x, sizeof(x))) {
      out("ERR RX8900 at 0x32 stopped answering");
      return;
    }
    (void)g_rtc.power_lost(lost);
    const std::uint8_t f = r[drv::Rx8900::kRegFlag];
    if (time_ok) {
      OUTF("RX8900  unix %lu  time %s", static_cast<unsigned long>(t), lost ? "NOT SET (dock, or rtc set)" : "set");
    } else {
      OUTF("RX8900  no time: %s", (f & drv::Rx8900::kFlagVlf) != 0U ? "VLF flag set, supply was lost (rtc fix restarts it)"
                                                                    : "never set up, or no date (rtc fix)");
    }
    OUTF("flags 0x%02x (VLF %d, VDET %d)  ext 0x%02x ctrl 0x%02x  backup 0x%02x  mark 0x%02x  temp %d C", f,
         (f & drv::Rx8900::kFlagVlf) ? 1 : 0, (f & drv::Rx8900::kFlagVdet) ? 1 : 0, r[drv::Rx8900::kRegExtension],
         r[drv::Rx8900::kRegControl], x[1], r[drv::Rx8900::kRegMark], drv::Rx8900::celsius(x[0]));
    OUTF("raw time %02x %02x %02x %02x %02x %02x %02x (sec min hour wd day month year)", r[0], r[1], r[2], r[3], r[4],
         r[5], r[6]);
    return;
  }
  std::uint8_t st = 0, bk = 0, ck = 0;
  const bool ok = time_ok && g_rtc.power_lost(lost) &&
                  g_i2c.read_reg(drv::Rv3028::kAddr, drv::Rv3028::kRegStatus, &st, 1U);
  if (!ok) {
    out(g_rtc.kind() == RtcKind::kNone ? kNoRtc : "ERR RV-3028 at 0x52 stopped answering");
    return;
  }
  (void)rtc_config_ok(bk, ck);
  OUTF("RV-3028  unix %lu  PORF %d  BSF %d  status 0x%02x", static_cast<unsigned long>(t), lost ? 1 : 0,
       (st & drv::Rv3028::kStatusBsf) ? 1 : 0, st);
  OUTF("EE backup 0x%02x (BSM %u, TCE %d, TCR %u)  clkout 0x%02x  [rtc fix writes the Key config]", bk,
       (bk >> 2) & 3U, (bk & drv::Rv3028::kBackupTce) ? 1 : 0, bk & 3U, ck);
}

void c_lse(const Args&) {
  // R2: STM32 LSE in bypass mode from the RV-3028 CLKOUT on PC14. CLKOUT is
  // off by default, so switch it on for the test and off again after.
  std::uint32_t t = 0;
  (void)g_rtc.read_unix(t);  // looks for the chip
  if (g_rtc.kind() == RtcKind::kRx8900) {
    out("SKIP the RX8900 adapter has no clock output to PC14, so R2 can't run with it");
    return;
  }
  if (!g_rtc.set_clkout(true)) {
    out("ERR no RV-3028 at 0x52");
    return;
  }
  g_clock.delay_ms(10U);
  const bool ok = stm32::lse_bypass_start();
  out(ok ? "OK LSE ready (bypass from RV-3028 CLKOUT)" : "FAIL LSE not ready: check RTC_CLKOUT on PC14 (module pin 2)");
  stm32::lse_bypass_stop();
  (void)g_rtc.set_clkout(false);
  out("LSE stopped, CLKOUT off again");
}

// E4 (atecc_setup.hpp). The output comes in bursts and the RTT buffer drops
// what does not fit, so give the host time after each line.
void out_slowly(const char* line) {
  out(line);
  g_clock.delay_ms(25U);
}
bool random_bytes(std::uint8_t* dst, std::size_t len) { return g_trng.fill(dst, len); }

void c_atecc(const Args& a) {
  const bringup::AteccBench bench{g_atecc, out_slowly, random_bytes, now_ms};
  if (a.is(1, "plan")) {
    (void)bringup::atecc_show_plan(bench);
    return;
  }
  if (a.is(1, "cuttest")) {  // spare chip only: refused when a vault owns the chip
    (void)bringup::atecc_cuttest(bench, a.v[2]);
    return;
  }
#if defined(KND_ATECC_LOCK)
  if (a.is(1, "setup") && a.is(2, "config") && a.has(3)) {
    (void)bringup::atecc_setup_config(bench, a.v[3], a.v[4]);
    return;
  }
  if (a.is(1, "setup") && a.is(2, "data") && a.has(3)) {
    (void)bringup::atecc_setup_data(bench, a.v[3]);
    return;
  }
  if (a.is(1, "sparetest") && a.has(2)) {
    (void)bringup::atecc_sparetest(bench, a.v[2]);
    return;
  }
  if (a.is(1, "setup") || a.is(1, "sparetest")) {
    out("ERR atecc setup config <serial> <CRC> | atecc setup data <serial> | atecc sparetest <serial>");
    out("    <serial> = the 18 hex digits after SN in the answer to: atecc");
    out("    <CRC> = the planned CRC in the answer to: atecc plan. Compare the plan with the docs first.");
    return;
  }
#else
  if (a.is(1, "setup") || a.is(1, "sparetest")) {
    out("ERR this image can't lock a chip: flash bringup-atecclock (knd_flash.ps1)");
    return;
  }
#endif
  if (!g_atecc.wake()) {
    out("ERR no wake response (0x60)");
    return;
  }
  if (a.is(1, "rand")) {
    std::uint8_t r[32];
    if (g_atecc.random(r)) {
      OUTF("%02x%02x%02x%02x%02x%02x%02x%02x... (fixed FFFF0000.. pattern until the config is locked)", r[0], r[1],
           r[2], r[3], r[4], r[5], r[6], r[7]);
    } else {
      out("ERR");
    }
  } else {
    std::uint8_t rev[4] = {}, sn[9] = {}, cfg[32] = {};
    const bool ok = g_atecc.info(rev) && g_atecc.serial_number(sn) && g_atecc.read_config32(2, cfg);
    if (ok) {
      OUTF("rev %02x %02x %02x %02x  SN %02x%02x%02x%02x%02x%02x%02x%02x%02x", rev[0], rev[1], rev[2], rev[3],
           sn[0], sn[1], sn[2], sn[3], sn[4], sn[5], sn[6], sn[7], sn[8]);
      OUTF("LockValue 0x%02x  LockConfig 0x%02x  (0x55 = unlocked)", cfg[22], cfg[23]);
    } else {
      OUTF("ERR status 0x%02x", g_atecc.last_status());
    }
  }
  (void)g_atecc.sleep();
}

void c_oled(const Args& a) {
  if (a.is(1, "off")) {
    out(g_oled.set_on(false) ? "OK" : "ERR");
  } else if (a.is(1, "pwr")) {
    // Modular carrier Q_OLED (PB0 = OLED_EN_N, LOW = powered). No-op on Rev A.
    std::uint32_t v = 1;
    (void)a.u32(2, v);
    if (v == 0U) {
      g_oled_port.power_off();
      out("OK OLED off (PB13/PB14 Analog, then PB0 HIGH)");
    } else if (oled_start()) {
      oled_lines("KEY_N_DOCK", "OLED ON");
      OUTF("OK OLED on (PB0 LOW), found on %s", oled_bus_text());
    } else {
      out("ERR PB0 is LOW but no ACK at 0x3C on I2C1 or I2C2");
    }
  } else if (a.is(1, "bus")) {
    // Where the JP_OI2C shunts put the module. Looks again each time, so it
    // follows the shunts when they are moved.
    const bool was_off = !g_oled_port.powered();
    const bool found = g_oled_port.power_on();
    OUTF("%s%s", found ? "OLED on " : "no OLED at 0x3C on I2C1 or I2C2", found ? oled_bus_text() : "");
    if (was_off) out("note: this switched the OLED supply on (oled pwr 0 switches it off)");
  } else {
    const bool ok = oled_start();
    if (ok) {
      std::uint8_t f[drv::Ssd1306::kFrameBytes];
      for (std::size_t i = 0; i < sizeof(f); ++i) f[i] = (i / 128U) % 2U ? 0xAAU : 0x55U;  // checkerboard
      (void)g_oled.show(f);
      g_clock.delay_ms(1500U);
      oled_lines("KEY_N_DOCK", "OLED OK");
    }
    if (ok) {
      OUTF("OK checkerboard then text, on %s", oled_bus_text());
    } else {
      out("ERR no ACK at 0x3C on I2C1 or I2C2");
    }
  }
}

void c_comms(const Args& a) {
  if (a.is(1, "off")) {
    g_comms->power_down();
    out("OK Comms off (COMMS_EN/USB_EN LOW, PA9 GPIO LOW)");
  } else if (a.is(1, "on")) {
    g_comms->power_down();
    g_comms->power_up(a.is(2, "usb"));
    out(a.is(2, "usb") ? "OK Comms on with USB_EN" : "OK Comms on (BLE only)");
  } else {
    OUTF("Comms %s", g_comms->powered() ? "on" : "off");
  }
}

const char* status_text(vault::Status s) { return s == vault::Status::kOk ? "OK" : "ERR (Comms off?)"; }

void c_ping(const Args& a) {
  std::uint32_t n = 10;
  (void)a.u32(1, n);
  std::uint32_t ok = 0;
  for (std::uint32_t i = 0; i < n; ++i) {
    if (g_comms->ping(i) == vault::Status::kOk) ++ok;
    g_clock.delay_ms(20U);
  }
  OUTF("sent %lu/%lu PING frames (count them on the Comms RTT console)", static_cast<unsigned long>(ok),
       static_cast<unsigned long>(n));
}

void c_ble(const Args& a) {
  std::uint32_t slot = 0;
  (void)a.u32(1, slot);
  out(status_text(g_comms->mode_ble(static_cast<std::uint8_t>(slot))));
}

void c_usb(const Args&) { out(status_text(g_comms->mode_usb())); }

void c_pair(const Args& a) {
  std::uint32_t slot = 0;
  if (!a.u32(1, slot) || !a.has(2) || std::strlen(a.v[2]) != 6U) {
    out("ERR pair <slot 0-3> <6-digit passkey>");
    return;
  }
  out(status_text(g_comms->pair(static_cast<std::uint8_t>(slot), a.v[2])));
}

void c_type(const Args& a) {
  // Types the rest of the line (test text only: this is the bring-up image).
  proto::HidKeystroke keys[64];
  std::size_t n = 0;
  for (std::size_t w = 1; w < a.n && n < 64U; ++w) {
    if (w > 1U && vault::ascii_to_hid_us(' ', keys[n])) ++n;
    for (const char* p = a.v[w]; *p != '\0' && n < 64U; ++p) {
      if (vault::ascii_to_hid_us(*p, keys[n])) ++n;
    }
  }
  if (n == 0U) {
    out("ERR type <text>");
    return;
  }
  out(status_text(g_comms->type_keys(keys, n)));
}

void c_pa9(const Args& a) {
  // C4 only: drives PA9 HIGH while COMMS_EN = 0 to prove U9 (Ioff) blocks
  // back-powering. Violates invariant 2 on purpose; needs "high yes".
  if (!(a.is(1, "high") && a.is(2, "yes"))) {
    out("ERR pa9 high yes  (bring-up test C4 only; any key restores LOW)");
    return;
  }
  g_comms->power_down();
  g_gpio.write(board::kVaultTx, true);
  out("PA9 HIGH with COMMS_EN LOW: measure COMMS_3V3 now (expect < 0.1 V). Any key ends.");
  while (!host_abort()) {
  }
  g_gpio.write(board::kVaultTx, false);
  out("PA9 LOW again");
}

void c_trng(const Args&) {
  std::uint8_t r[16];
  if (!g_trng.fill(r, sizeof(r))) {
    out("ERR TRNG");
    return;
  }
  OUTF("%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x", r[0], r[1], r[2], r[3], r[4], r[5], r[6],
       r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
}

void c_flash(const Args& a) {
  if (!a.is(1, "test")) {
    OUTF("page %lu is %s; ECC errors %lu. Use: flash test [force]", static_cast<unsigned long>(kScratchPage),
         flash_scratch_blank() ? "erased" : "NOT erased", static_cast<unsigned long>(stm32::Flash::ecc_errors()));
    return;
  }
  if (!flash_scratch_blank() && !a.is(2, "force")) {
    out("ERR page 127 holds data (vault bank B). 'flash test force' erases it.");
    return;
  }
  std::uint32_t e = 0, p = 0;
  const bool ok = flash_test(e, p);
  OUTF("%s  erase ~%lu us  program %lu us/dword (V8)", ok ? "OK" : "FAIL", static_cast<unsigned long>(e),
       static_cast<unsigned long>(p));
}

void c_pbkdf2(const Args& a) {
  std::uint32_t it = 16384;
  (void)a.u32(1, it);
  const std::uint8_t pw[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  const std::uint8_t salt[16] = {};
  std::uint8_t out32[32];
  const std::uint32_t t0 = now_ms();
  crypto::pbkdf2_sha256(pw, sizeof(pw), salt, sizeof(salt), it, out32, sizeof(out32));
  const std::uint32_t dt = now_ms() - t0;
  crypto::wipe(out32, sizeof(out32));
  OUTF("PBKDF2-SHA256 %lu iterations: %lu ms (V10; product uses 16384)", static_cast<unsigned long>(it),
       static_cast<unsigned long>(dt));
}

void c_stop2(const Args& a) {
  // stop2 <s>: the sleep timer the product uses to lock an open vault (3.6b).
  std::uint32_t s = 0;
  if (a.has(1) && (!a.u32(1, s) || s < 1U || s > stm32::kSleepTimerMaxMs / 1000U)) {
    OUTF("ERR stop2 [<seconds 1..%lu>]", static_cast<unsigned long>(stm32::kSleepTimerMaxMs / 1000U));
    return;
  }
  if (s != 0U) OUTF("The sleep timer (LPTIM1 on the LSI) wakes it after %lu s.", static_cast<unsigned long>(s));
  out(g_alarm_wake ? "STOP2 now: wake with any button, Hall, USB or the clock alarm on PC13. Measure current now (3.1)."
                   : "STOP2 now: wake with any button (Up/Enter/Down), Hall or USB. Measure current now (3.1).");
  out("OLED: asleep, PB13/PB14 Analog, PB0 HIGH (it only keeps its supply through a closed JP_KOLED).");
  // Display and charge pump off first: with JP_KOLED closed the module stays
  // powered and this is its sleep state (O3 case a).
  const bool had_oled = g_oled_port.bus() != vault::OledPort::Bus::kNone;
  if (had_oled) (void)g_oled.set_on(false);
  g_oled_port.power_off();
  g_gpio.write(board::kVaultLedN, true);
  g_clock.delay_ms(20U);
  const bool timer = s != 0U && stm32::SleepTimer::start(s * 1000U);
  if (s != 0U && !timer) out("FAIL the sleep timer did not start (LSI or LPTIM1): wake it with a button");
  const stm32::WakeSource w = stm32::enter_stop2(docked(), g_alarm_wake);
  const std::uint32_t least = timer ? stm32::SleepTimer::stop() : 0U;
  (void)stm32::Trng::enable_clock();
  // Supply back before anything uses I2C1 again.
  if (oled_start()) oled_lines("KEY_N_DOCK", "AWAKE");
  OUTF("woke: %s", stm32::wake_source_name(w));
  if (timer) {
    OUTF("sleep timer: %s, at least %lu ms", w == stm32::WakeSource::kTimer ? "ran out" : "not over", static_cast<unsigned long>(least));
  }
  if (g_alarm_wake) {
    // One sleep per `rtc alarm`. Whatever woke it, switch the timer off: the
    // RX8900's would come round again.
    set_alarm_wake(false);
    (void)g_rtc.wake_cancel();
  }
}

// ---- IR (Key side). IR_PWR is cut by the Hall interlock unless docked.
bool ir_ready(const Args& a, std::size_t baud_arg) {
  std::uint32_t baud = hw::kOpticalIrBaud;
  (void)a.u32(baud_arg, baud);
  if (baud < 1200U || baud > 230400U) {
    out("ERR baud 1200..230400");
    return false;
  }
  g_ir->set_baud(stm32::kCoreHz, baud);
  g_ir_baud = baud;
  if (!docked()) out("WARN not docked: IR_PWR is off (Hall interlock), nothing will be sent or received");
  return true;
}

void ir_report(const bringup::IrCalStats& s, std::uint32_t t_s) {
  char l[96];
  bringup::format_csv(l, sizeof(l), t_s, g_ir_baud, s, g_ir->rx_errors());
  out(l);
}

void c_ir(const Args& a) {
  std::uint32_t secs = 10;
  if (a.is(1, "tx") && a.is(2, "square")) {
    if (!ir_ready(a, 3)) return;
    (void)a.u32(4, secs);
    std::uint8_t buf[32];
    std::memset(buf, 0x55, sizeof(buf));
    const std::uint32_t t0 = now_ms();
    while (now_ms() - t0 < secs * 1000U && !host_abort()) g_ir->send(buf, sizeof(buf));
    out("done");
  } else if (a.is(1, "tx") && a.is(2, "prbs")) {
    if (!ir_ready(a, 3)) return;
    (void)a.u32(4, secs);
    std::uint8_t f[bringup::kTestFrameBytes];
    std::uint16_t seq = 0;
    const std::uint32_t t0 = now_ms();
    while (now_ms() - t0 < secs * 1000U && !host_abort()) {
      bringup::make_test_frame(seq++, f);
      g_ir->send(f, sizeof(f));
    }
    OUTF("sent %u test frames", static_cast<unsigned>(seq));
  } else if (a.is(1, "rx") || a.is(1, "idle") || a.is(1, "ack")) {
    // rx <baud> <s>: count test frames; idle <s>: count anything (ambient
    // false triggers); ack <baud> <s>: answer every test frame with an ACK
    // (round-trip timing measured on the Dock with "ir rtt").
    const bool idle = a.is(1, "idle");
    if (!ir_ready(a, idle ? 99 : 2)) return;
    (void)a.u32(idle ? 2 : 3, secs);
    if (!g_ir->rx_enable(true)) {
      out("ERR! receiver not enabled (not docked?)");
      return;
    }
    bringup::IrCalRx rx;
    vault::IrParser parser;
    vault::IrFrame fr{};
    std::uint32_t t0 = now_ms(), last = t0;
    std::uint32_t acks = 0;
    if (!a.is(1, "ack")) out(bringup::kCsvHeader);
    while (now_ms() - t0 < secs * 1000U && !host_abort()) {
      std::uint8_t b = 0;
      while (g_ir->read_byte(b)) {
        rx.feed(b);
        if (a.is(1, "ack") && parser.feed(b, fr) && static_cast<std::uint8_t>(fr.type) == bringup::kTestType) {
          std::uint8_t ack[16];
          const std::size_t n = vault::encode_ir_frame(proto::IrFrameType::kAck, fr.seq, 0, nullptr, 0, ack, sizeof(ack));
          g_ir->send(ack, n);
          ++acks;
        }
      }
      if (!a.is(1, "ack") && now_ms() - last >= 1000U) {
        last = now_ms();
        ir_report(rx.stats(), (last - t0) / 1000U);
      }
    }
    (void)g_ir->rx_enable(false);
    if (a.is(1, "ack")) OUTF("ACKed %lu test frames", static_cast<unsigned long>(acks));
    ir_report(rx.stats(), (now_ms() - t0) / 1000U);
    OUTF("BER %lu ppm, other frames %lu", static_cast<unsigned long>(bringup::ber_ppm(rx.stats())),
         static_cast<unsigned long>(rx.stats().other_frames));
  } else if (a.is(1, "echo")) {
    // Own-echo: receiver on while sending (5.4).
    if (!ir_ready(a, 2)) return;
    std::uint32_t n = 100;
    (void)a.u32(3, n);
    if (!g_ir->rx_enable(true)) {
      out("ERR! receiver not enabled (not docked?)");
      return;
    }
    bringup::IrCalRx rx;
    std::uint8_t f[bringup::kTestFrameBytes];
    for (std::uint32_t i = 0; i < n; ++i) {
      bringup::make_test_frame(static_cast<std::uint16_t>(i), f);
      g_ir->send(f, sizeof(f));
      std::uint8_t b = 0;
      while (g_ir->read_byte(b)) rx.feed(b);
    }
    g_clock.delay_ms(50U);
    std::uint8_t b = 0;
    while (g_ir->read_byte(b)) rx.feed(b);
    (void)g_ir->rx_enable(false);
    OUTF("sent %lu frames, own echo: %lu bytes, %lu whole frames", static_cast<unsigned long>(n),
         static_cast<unsigned long>(rx.stats().bytes), static_cast<unsigned long>(rx.stats().frames_ok));
  } else {
    out("ir tx square <baud> <s> | tx prbs <baud> <s> | rx <baud> <s> | idle <s> | echo <baud> <n> | ack <baud> <s>");
  }
}

void c_tune(const Args& a) {
  // Same as the product's RTT "IR" lines (knd/ir_tuning.hpp).
  if (a.n < 3) {
    for (const ir::Param& p : ir::kParams) {
      OUTF("%s %lu (%lu..%lu)", p.name, static_cast<unsigned long>(ir::tuning().*(p.field)),
           static_cast<unsigned long>(p.min), static_cast<unsigned long>(p.max));
    }
  } else {
    std::uint32_t v = 0;
    out(a.u32(2, v) ? ir::result_text(ir::set(a.v[1], v)) : "ERR tune <name> <value>");
  }
  const char* w = ir::check(ir::tuning());
  out(w != nullptr ? w : "IR CHECK OK");
}

const bringup::Command kCmds[] = {
    {"selftest", ": run all non-destructive checks (also runs at boot)", c_selftest},
    {"info", ": chip id, UID, uptime", c_info},
    {"led", "<0|1>: LED_V", c_led},
    {"btn", "[s]: show buttons and Hall live", c_btn},
    {"adc", ": AAA and VDDA in mV", c_adc},
    {"i2c", ": scan I2C1, and I2C2 when the OLED is there (expect 3C 52 60)", c_i2c},
    {"rtc", "[set <unix>|fix|clkout <0|1>|alarm [<s>]]: clock chip (RV-3028 or RX8900 adapter): time, flags, "
            "settings, alarm for a stop2 wake",
     c_rtc},
    {"lse", ": R2, STM32 LSE in bypass mode from the RV-3028 CLKOUT", c_lse},
#if defined(KND_ATECC_LOCK)
    {"atecc", "[rand|plan|cuttest|setup config <SN> <CRC>|setup data <SN>|sparetest <SN>]: ATECC608B. SETUP IS FOR GOOD",
     c_atecc},
#else
    {"atecc", "[rand|plan|cuttest [<8 digits>]]: ATECC608B revision, serial, locks; plan = config; cuttest: "
              "SPARE chip only",
     c_atecc},
#endif
    {"oled", "[off|pwr <0|1>|bus]: test pattern / sleep / Q_OLED supply / which I2C bus", c_oled},
    {"comms", "[on [usb]|off]: Comms rails (U7/U8) and PA9", c_comms},
    {"ping", "[n]: send n PING frames to Comms", c_ping},
    {"ble", "<slot>: Comms MODE_BLE", c_ble},
    {"usb", ": Comms MODE_USB (needs comms on usb)", c_usb},
    {"pair", "<slot> <passkey>: BLE pairing with a 6-digit passkey", c_pair},
    {"type", "<text>: type test text through Comms", c_type},
    {"pa9", "high yes: test C4 only (PA9 HIGH with Comms off)", c_pa9},
    {"trng", ": 16 random bytes", c_trng},
    {"flash", "[test [force]]: erase/program timing on page 127", c_flash},
    {"pbkdf2", "[iterations]: time the PIN KDF (V10)", c_pbkdf2},
    {"stop2", "[<s>]: sleep until a button/Hall/USB wake (or the clock alarm after rtc alarm <s>), OLED supply off "
              "(3.1); with <s> it wakes itself after s seconds (3.6b)",
     c_stop2},
    {"ir", "...: IR calibration (type ir for the list)", c_ir},
    {"tune", "[<name> <value>]: IR timing (knd/ir_tuning.hpp)", c_tune},
};
}  // namespace

int main() {
  stm32::Gpio::enable_clocks();
  board::apply_safe_pin_state(g_gpio);  // invariants 2 and 5 first
  stm32::clock_init_80mhz();
  SysTickClock::start(stm32::kCoreHz);
  rtt::init();
  (void)stm32::Trng::enable_clock();
  g_i2c.init();
  // OLED supply before the first I2C1 transfer: after reset PB0 is HIGH, and
  // an unpowered module on the shared bus can hold SDA/SCL (the selftest asks
  // the RTC and the ATECC608B before it comes to the OLED).
  (void)g_oled_port.power_on();

  static stm32::UsartTx comms_uart(stm32::kUsart1Base, stm32::kCoreHz, hw::kCommsUartBaud, false);
  static vault::CommsLink comms{g_gpio, comms_uart, g_clock,
                                {board::kVaultTx, board::kCommsEn, board::kUsbEn, board::kAfUsart1}};
  static stm32::IrPort ir(g_gpio, stm32::kCoreHz);
  g_comms_uart = &comms_uart;
  g_comms = &comms;
  g_ir = &ir;

  g_clock.delay_ms(200U);  // give the host time to attach RTT
  out("");
  out("=== KEY_N_DOCK key_bringup (Key STM32L431) ===");
#if defined(KND_ATECC_LOCK)
  out("*** THIS IMAGE CAN LOCK THE ATECC608B FOR GOOD (atecc setup ...). Flash bringup again when done. ***");
#endif
  (void)selftest();
  out("type help");

  static bringup::Shell shell(kCmds, sizeof(kCmds) / sizeof(kCmds[0]), out);
  for (;;) {
    const int c = rtt::read_byte();
    if (c >= 0) (void)shell.feed(static_cast<char>(c));
  }
}
