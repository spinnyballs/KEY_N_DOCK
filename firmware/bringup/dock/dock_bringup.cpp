// dock_bringup: Dock (RP2040) bring-up and self-test image, for the Rev A
// Dock half and for the modular carrier's stock Raspberry Pi Pico (build
// with KND_DOCK_BOARD=pico). Console = USB CDC (any serial terminal).
// Plan: docs/bringup_plan.md §4.2, 4.3, 4.6, 4.7, §6; IR modes:
// docs/ir_calibration_plan.md §4. Day-one use: docs/day_one_checklist.md.
//
// At power-up it runs the self-test once (shown on the OLED, and printed when
// a terminal connects: type "selftest" to see it again). Flash and microSD
// tests only touch a blank scratch sector / their own KNDTEST.BIN file.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "dock_drivers.hpp"
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "knd/bringup/ir_cal.hpp"
#include "knd/bringup/shell.hpp"
#include "knd/dock/board_rev_a.hpp"
#include "knd/dock/storage.hpp"
#include "knd/drivers/rtc_chip.hpp"
#include "knd/ir_tuning.hpp"
#include "knd/protocols.hpp"
#include "knd/vault/ir_link.hpp"
#include "pico/stdio_usb.h"
#include "pico/stdlib.h"

namespace {
using namespace knd;
using namespace knd::dock;
using bringup::Args;

#if defined(KND_DOCK_PICO)
constexpr const char* kBoard = "modular carrier + Pico";
constexpr std::uint8_t kJedecCap = 0x15;  // W25Q16 2 MB
#else
constexpr const char* kBoard = "Rev A";
constexpr std::uint8_t kJedecCap = 0x16;  // W25Q32 4 MB
#endif
// Scratch sector: the last staging data sector (vault.enc chunks land there
// only for an unfinished backup). Used only when erased, unless forced.
constexpr std::uint32_t kScratch = kStagingDataAddr + (kStagingDataSectors - 1U) * kSector;

rp2040::I2c0 g_i2c;
rp2040::Rtc g_rtc(g_i2c);  // U104: RV-3028 (0x52) or the PCF8563 adapter board on its pads (0x51)
using RtcKind = drv::RtcChip::Kind;
constexpr const char* kNoRtc = "no clock chip at 0x52 (RV-3028) or 0x51 (PCF8563 adapter)";
rp2040::Display g_disp(g_i2c);
rp2040::NorFlash g_flash;
rp2040::SdStore g_sd;
rp2040::IrUart g_ir;
std::uint32_t g_ir_baud = board::kIrBaud;
char g_boot_result[24] = "not run";

void out(const char* line) { std::printf("%s\r\n", line); }
#define OUTF(...)                               \
  do {                                          \
    char _l[192];                               \
    std::snprintf(_l, sizeof(_l), __VA_ARGS__); \
    out(_l);                                    \
  } while (0)

std::uint32_t now_ms() { return to_ms_since_boot(get_absolute_time()); }
bool host_abort() { return getchar_timeout_us(0) >= 0; }
bool low(unsigned pin) { return !gpio_get(pin); }
void led(bool on) { gpio_put(board::kPinLedN, !on); }

bool scratch_blank() {
  std::uint8_t b[256];
  for (std::uint32_t off = 0; off < kSector; off += sizeof(b)) {
    g_flash.read(kScratch + off, b, sizeof(b));
    for (auto x : b) {
      if (x != 0xFFU) return false;
    }
  }
  return true;
}

bool flash_test(std::uint32_t& erase_ms, std::uint32_t& prog_ms) {
  std::uint32_t t0 = now_ms();
  if (!g_flash.erase_sector(kScratch)) return false;
  erase_ms = now_ms() - t0;
  std::uint8_t page[256];
  t0 = now_ms();
  for (std::uint32_t p = 0; p < kSector / sizeof(page); ++p) {
    for (std::size_t i = 0; i < sizeof(page); ++i) page[i] = static_cast<std::uint8_t>(i * 7U + p);
    if (!g_flash.program(kScratch + p * sizeof(page), page, sizeof(page))) return false;  // verifies
  }
  prog_ms = now_ms() - t0;
  return g_flash.erase_sector(kScratch);
}

bool rtc_dock_config(std::uint8_t& bk, std::uint8_t& ck) {
  return g_i2c.read_reg(drv::Rv3028::kAddr, drv::Rv3028::kRegEeBackup, &bk, 1U) &&
         g_i2c.read_reg(drv::Rv3028::kAddr, drv::Rv3028::kRegEeClkout, &ck, 1U) &&
         drv::Rv3028::backup_value(bk, drv::Rv3028::kDockConfig) == bk &&
         drv::Rv3028::clkout_value(ck, drv::Rv3028::kDockConfig) == ck;
}

// Writes, reads back and removes KNDTEST.BIN (size bytes). Reports KB/s.
bool sd_test(std::uint32_t size, std::uint32_t& wr_kbs, std::uint32_t& rd_kbs, const char*& why) {
  why = "";
  if (!g_sd.card_present()) {
    why = "no card (CD pin)";
    return false;
  }
  (void)g_sd.remove("KNDTEST.BIN");
  std::uint8_t buf[512];
  std::uint32_t t0 = now_ms();
  if (g_sd.create("KNDTEST.BIN") != hal::FsResult::kOk) {
    why = "mount/create failed (FAT32 card? R6)";
    return false;
  }
  for (std::uint32_t off = 0; off < size; off += sizeof(buf)) {
    for (std::size_t i = 0; i < sizeof(buf); ++i) buf[i] = static_cast<std::uint8_t>((off + i) * 13U);
    if (g_sd.append(buf, sizeof(buf)) != hal::FsResult::kOk) {
      g_sd.abort_and_remove();
      why = "write failed";
      return false;
    }
  }
  if (g_sd.close() != hal::FsResult::kOk) {
    why = "close failed";
    return false;
  }
  const std::uint32_t tw = now_ms() - t0;
  t0 = now_ms();
  bool ok = true;
  for (std::uint32_t off = 0; off < size && ok; off += sizeof(buf)) {
    ok = g_sd.read("KNDTEST.BIN", off, buf, sizeof(buf)) == hal::FsResult::kOk;
    for (std::size_t i = 0; i < sizeof(buf) && ok; ++i) ok = buf[i] == static_cast<std::uint8_t>((off + i) * 13U);
  }
  const std::uint32_t tr = now_ms() - t0;
  (void)g_sd.remove("KNDTEST.BIN");
  wr_kbs = tw == 0U ? 0U : size / tw;  // bytes/ms = KB/s
  rd_kbs = tr == 0U ? 0U : size / tr;
  if (!ok) why = "read-back mismatch";
  return ok;
}

bool selftest() {
  bringup::SelfTest t(out);
  char d[80];

  std::uint8_t id[3] = {};
  const bool jid = rp2040::NorFlash::jedec_id(id);
  std::snprintf(d, sizeof(d), "JEDEC %02X %02X %02X (want EF 40 %02X)", id[0], id[1], id[2], kJedecCap);
  t.result("qspi_id", jid && id[0] == 0xEFU && id[1] == 0x40U && id[2] == kJedecCap, d);

  if (scratch_blank()) {
    std::uint32_t e = 0, p = 0;
    const bool f = flash_test(e, p);
    std::snprintf(d, sizeof(d), "0x%06lX erase %lu ms, 4 KB program+verify %lu ms",
                  static_cast<unsigned long>(kScratch), static_cast<unsigned long>(e), static_cast<unsigned long>(p));
    t.result("qspi_rw", f, f ? d : "erase/program/verify failed");
  } else {
    t.skip("qspi_rw", "scratch sector holds a backup chunk (flash test force)");
  }

  bool wrote = false;
  bool cfg = g_rtc.chip().begin(wrote);
  if (g_rtc.chip().kind() == RtcKind::kPcf8563) {
    std::uint8_t ctrl[2] = {}, clk = 0xFF;
    cfg = cfg && g_i2c.read_reg(drv::Pcf8563::kAddr, drv::Pcf8563::kRegCtrl1, ctrl, 2U) &&
          g_i2c.read_reg(drv::Pcf8563::kAddr, drv::Pcf8563::kRegClkout, &clk, 1U) &&
          (clk & drv::Pcf8563::kClkoutFe) == 0U;
    // On the Dock the adapter's SJ1 link stays open (it would charge the CR2032).
    std::snprintf(d, sizeof(d), "PCF8563: ctrl1 0x%02x clkout 0x%02x%s, keep SJ1 open",
                  ctrl[0] & drv::Pcf8563::kCtrl1Used, clk & (drv::Pcf8563::kClkoutFe | drv::Pcf8563::kClkoutFdMask),
                  wrote ? " (written now)" : "");
    t.result("rtc_cfg", cfg, cfg ? d : "PCF8563 at 0x51 does not take its settings");
  } else if (g_rtc.chip().kind() == RtcKind::kRv3028) {
    std::uint8_t bk = 0, ck = 0;
    cfg = cfg && rtc_dock_config(bk, ck);
    std::snprintf(d, sizeof(d), "RV-3028: EE backup 0x%02x clkout 0x%02x TCE %s%s", bk, ck,
                  (bk & drv::Rv3028::kBackupTce) ? "ON (BAD: CR2032!)" : "off", wrote ? " (written now)" : "");
    t.result("rtc_cfg", cfg && (bk & drv::Rv3028::kBackupTce) == 0U, d);
  } else {
    t.result("rtc_cfg", false, kNoRtc);
  }
  std::uint32_t a = 0, b = 0;
  bool tick = g_rtc.chip().read_unix(a);
  sleep_ms(1100);
  tick = tick && g_rtc.chip().read_unix(b) && (b - a == 1U || b - a == 2U);
  t.result("rtc_tick", tick,
           tick ? "counts seconds"
                : g_rtc.chip().kind() == RtcKind::kPcf8563 ? "not counting: check crystal Y1 and C1 on the adapter"
                                                           : "seconds counter not running");
  bool lost = true;
  (void)g_rtc.chip().power_lost(lost);
  std::snprintf(d, sizeof(d), "%s", lost ? "clock not set: set it with TIME <unix> in the product image" : "set");
  t.result("rtc_time", true, d);

  const bool oled = g_disp.init();
  if (oled) g_disp.show("SELFTEST", "RUNNING");
  t.result("oled", oled, oled ? "0x3C ok" : "no ACK at 0x3C (module pin order?)");

  std::uint32_t wr = 0, rd = 0;
  const char* why = "";
  if (!g_sd.card_present()) {
    t.skip("sd", "no card inserted");
  } else {
    const bool sd = sd_test(64U * 1024U, wr, rd, why);
    std::snprintf(d, sizeof(d), "64 KB write %lu KB/s, read %lu KB/s", static_cast<unsigned long>(wr),
                  static_cast<unsigned long>(rd));
    t.result("sd", sd, sd ? d : why);
  }

  const bool stuck = low(board::kPinBtnRestore) || low(board::kPinBtnUsbMsc);
  t.result("buttons", !stuck, stuck ? "a button reads pressed" : "all released");

  // TLV3201 output idles HIGH with no IR (trap 6); 1 s of silence expected.
  const bool idle_high = gpio_get(board::kPinIrRx);
  std::uint32_t junk = 0;
  std::uint8_t x = 0;
  while (rp2040::IrUart::read_byte(x)) {
  }
  const std::uint32_t t0 = now_ms();
  while (now_ms() - t0 < 1000U) {
    while (rp2040::IrUart::read_byte(x)) ++junk;
  }
  std::snprintf(d, sizeof(d), "RX line %s, %lu stray bytes in 1 s", idle_high ? "HIGH" : "LOW (polarity? trap 6)",
                static_cast<unsigned long>(junk));
  t.result("ir_idle", idle_high && junk == 0U, d);

  const bool all = t.summary();
  if (all) {
    std::snprintf(g_boot_result, sizeof(g_boot_result), "PASS");
  } else {
    std::snprintf(g_boot_result, sizeof(g_boot_result), "%u FAILED", static_cast<unsigned>(t.failed()));
  }
  if (oled) g_disp.show("SELFTEST", g_boot_result);
  return all;
}

// ------------------------------------------------------------------ commands
void c_selftest(const Args&) { (void)selftest(); }

void c_info(const Args&) {
  std::uint8_t id[3] = {};
  (void)rp2040::NorFlash::jedec_id(id);
  OUTF("KEY_N_DOCK dock_bringup  board %s  flash %02X %02X %02X  data area 0x%06lX", kBoard, id[0], id[1], id[2],
       static_cast<unsigned long>(kDockDataBase));
  OUTF("uptime %lu ms, boot selftest: %s", static_cast<unsigned long>(now_ms()), g_boot_result);
}

void c_led(const Args& a) {
  std::uint32_t v = 1;
  (void)a.u32(1, v);
  led(v != 0U);
  out("OK");
}

void c_btn(const Args& a) {
  std::uint32_t s = 10;
  (void)a.u32(1, s);
  OUTF("press buttons for %lu s (any key stops)", static_cast<unsigned long>(s));
  int last = -1;
  const std::uint32_t t0 = now_ms();
  while (now_ms() - t0 < s * 1000U && !host_abort()) {
    const int st = (low(board::kPinBtnRestore) ? 1 : 0) | (low(board::kPinBtnUsbMsc) ? 2 : 0) |
                   (low(board::kPinSdCardDetectN) ? 4 : 0);
    if (st != last) {
      OUTF("RESTORE %d  USB_MSC %d  SD card %s", st & 1, (st >> 1) & 1, (st & 4) ? "in" : "out");
      last = st;
    }
  }
}

void c_i2c(const Args&) {
  int n = 0;
  for (std::uint8_t addr = 0x08; addr < 0x78; ++addr) {
    if (g_i2c.probe(addr)) {
      OUTF("  0x%02x  %s", addr,
           addr == 0x3C ? "SSD1306 OLED" : addr == 0x52 ? "RV-3028 RTC" : addr == 0x51 ? "PCF8563 RTC (adapter board)" : "?");
      ++n;
    }
  }
  OUTF("%d device(s); expect 0x3C and the clock at 0x52 (RV-3028) or 0x51 (PCF8563 adapter)", n);
}

void c_rtc(const Args& a) {
  if (a.is(1, "set")) {
    std::uint32_t t = 0;
    if (!a.u32(2, t)) {
      out("ERR rtc set <unix seconds>");
      return;
    }
    out(g_rtc.chip().set_unix(t) ? "OK"
        : g_rtc.chip().kind() == RtcKind::kPcf8563 ? "ERR (the PCF8563 takes 946684800..4102444799, years 2000-2099)"
                                                   : "ERR");
    return;
  }
  if (a.is(1, "fix")) {
    bool wrote = false;
    if (!g_rtc.chip().begin(wrote)) {
      out(g_rtc.chip().kind() == RtcKind::kNone ? kNoRtc : "ERR");
    } else if (g_rtc.chip().kind() == RtcKind::kPcf8563) {
      out(wrote ? "OK PCF8563 settings written (CLKOUT off, timer and alarms off; calendar restarted if it was lost)"
                : "OK already correct");
    } else {
      out(wrote ? "OK EEPROM written (BSM level, trickle OFF, CLKOUT off)" : "OK already correct");
    }
    return;
  }
  if (a.is(1, "clkout")) {
    // PCF8563 adapter only: 32.768 kHz at TP_CLK for measuring the crystal
    // (open-drain, needs R2 fitted there). Off again at the next boot.
    std::uint32_t v = 0;
    if (!a.u32(2, v) || g_rtc.chip().kind() != RtcKind::kPcf8563) {
      out("ERR rtc clkout <0|1> (PCF8563 adapter only: the RV-3028's CLKOUT pin is not connected on the Dock)");
      return;
    }
    out(g_rtc.chip().set_clkout(v != 0U) ? (v != 0U ? "OK CLKOUT on, 32.768 kHz at TP_CLK (needs R2 10k)" : "OK CLKOUT off")
                                         : "ERR");
    return;
  }
  std::uint32_t t = 0;
  bool lost = true;
  const bool time_ok = g_rtc.chip().read_unix(t);  // also looks for the chip
  if (g_rtc.chip().kind() == RtcKind::kPcf8563) {
    std::uint8_t r[16] = {};
    if (!g_i2c.read_reg(drv::Pcf8563::kAddr, drv::Pcf8563::kRegCtrl1, r, sizeof(r))) {
      out("ERR PCF8563 at 0x51 stopped answering");
      return;
    }
    (void)g_rtc.chip().power_lost(lost);
    const bool vl = (r[drv::Pcf8563::kRegSeconds] & drv::Pcf8563::kSecondsVl) != 0U;
    if (time_ok) {
      OUTF("PCF8563  unix %lu  time %s", static_cast<unsigned long>(t), lost ? "NOT SET (rtc set, or TIME in the product image)" : "set");
    } else {
      OUTF("PCF8563  no time: %s", vl ? "VL flag set, supply was lost (rtc fix restarts it)" : "registers hold no date (rtc fix)");
    }
    OUTF("ctrl1 0x%02x ctrl2 0x%02x  VL %d  clkout 0x%02x (FE %d)  timer 0x%02x", r[0] & drv::Pcf8563::kCtrl1Used,
         r[1] & drv::Pcf8563::kCtrl2Used, vl ? 1 : 0, r[drv::Pcf8563::kRegClkout] & 0x83U,
         (r[drv::Pcf8563::kRegClkout] & drv::Pcf8563::kClkoutFe) ? 1 : 0, r[drv::Pcf8563::kRegTimerCtrl] & 0x83U);
    OUTF("raw time %02x %02x %02x %02x %02x %02x %02x (sec min hour day wd month year)", r[2], r[3], r[4], r[5], r[6],
         r[7], r[8]);
    return;
  }
  std::uint8_t bk = 0, ck = 0;
  if (!time_ok || !g_rtc.chip().power_lost(lost)) {
    out(g_rtc.chip().kind() == RtcKind::kNone ? kNoRtc : "ERR RV-3028 at 0x52 stopped answering");
    return;
  }
  (void)rtc_dock_config(bk, ck);
  OUTF("RV-3028  unix %lu  PORF %d  EE backup 0x%02x (BSM %u, TCE %d)  clkout 0x%02x", static_cast<unsigned long>(t),
       lost ? 1 : 0, bk, (bk >> 2) & 3U, (bk & drv::Rv3028::kBackupTce) ? 1 : 0, ck);
}

void c_oled(const Args&) {
  out(g_disp.init() ? "OK" : "ERR no ACK at 0x3C");
  g_disp.show("KEY_N_DOCK", "DOCK OLED OK");
}

void c_flash(const Args& a) {
  if (a.is(1, "test")) {
    if (!scratch_blank() && !a.is(2, "force")) {
      out("ERR scratch sector not erased (an unfinished backup?). 'flash test force' erases it.");
      return;
    }
    std::uint32_t e = 0, p = 0;
    const bool ok = flash_test(e, p);
    OUTF("%s erase %lu ms, 4 KB program+verify %lu ms", ok ? "OK" : "FAIL", static_cast<unsigned long>(e),
         static_cast<unsigned long>(p));
    return;
  }
  std::uint8_t id[3] = {};
  const bool ok = rp2040::NorFlash::jedec_id(id);
  OUTF("%s JEDEC %02X %02X %02X, data area 0x%06lX..0x%06lX", ok ? "OK" : "ERR", id[0], id[1], id[2],
       static_cast<unsigned long>(kDockDataBase), static_cast<unsigned long>(kDockFlashTop));
}

void c_sd(const Args& a) {
  std::uint32_t kb = 64;
  if (a.is(1, "bench")) (void)a.u32(2, kb);
  if (!a.is(1, "test") && !a.is(1, "bench")) {
    OUTF("card %s. Use: sd test | sd bench <KB>", g_sd.card_present() ? "present" : "absent");
    std::uint32_t cur = 0;
    char name[hal::IFileStore::kMaxName];
    while (g_sd.list_next(cur, name)) OUTF("  %s", name);
    return;
  }
  std::uint32_t wr = 0, rd = 0;
  const char* why = "";
  const bool ok = sd_test(kb * 1024U, wr, rd, why);
  OUTF("%s %lu KB: write %lu KB/s, read %lu KB/s %s", ok ? "OK" : "FAIL", static_cast<unsigned long>(kb),
       static_cast<unsigned long>(wr), static_cast<unsigned long>(rd), why);
}

bool ir_baud(const Args& a, std::size_t i) {
  std::uint32_t baud = board::kIrBaud;
  (void)a.u32(i, baud);
  if (baud < 1200U || baud > 230400U) {
    out("ERR baud 1200..230400");
    return false;
  }
  rp2040::IrUart::set_baud(baud);
  g_ir_baud = baud;
  return true;
}

void ir_csv(const bringup::IrCalStats& s, std::uint32_t t_s) {
  char l[96];
  bringup::format_csv(l, sizeof(l), t_s, g_ir_baud, s, rp2040::IrUart::rx_errors());
  out(l);
}

void c_ir(const Args& a) {
  std::uint32_t secs = 10;
  if (a.is(1, "tx") && (a.is(2, "square") || a.is(2, "prbs"))) {
    if (!ir_baud(a, 3)) return;
    (void)a.u32(4, secs);
    const std::uint32_t t0 = now_ms();
    std::uint16_t seq = 0;
    while (now_ms() - t0 < secs * 1000U && !host_abort()) {
      if (a.is(2, "square")) {
        std::uint8_t buf[32];
        std::memset(buf, 0x55, sizeof(buf));
        g_ir.send(buf, sizeof(buf));
      } else {
        std::uint8_t f[bringup::kTestFrameBytes];
        bringup::make_test_frame(seq++, f);
        g_ir.send(f, sizeof(f));
      }
    }
    OUTF("done (%u test frames)", static_cast<unsigned>(seq));
  } else if (a.is(1, "rx") || a.is(1, "idle")) {
    const bool idle = a.is(1, "idle");
    if (!idle && !ir_baud(a, 2)) return;
    (void)a.u32(idle ? 2 : 3, secs);
    bringup::IrCalRx rx;
    std::uint8_t b = 0;
    while (rp2040::IrUart::read_byte(b)) {
    }
    out(bringup::kCsvHeader);
    const std::uint32_t t0 = now_ms();
    std::uint32_t last = t0;
    while (now_ms() - t0 < secs * 1000U && !host_abort()) {
      while (rp2040::IrUart::read_byte(b)) rx.feed(b);
      if (now_ms() - last >= 1000U) {
        last = now_ms();
        ir_csv(rx.stats(), (last - t0) / 1000U);
      }
    }
    OUTF("total: ok %lu bad %lu bit errors %lu (BER %lu ppm) lost %lu junk %lu other %lu",
         static_cast<unsigned long>(rx.stats().frames_ok), static_cast<unsigned long>(rx.stats().frames_bad),
         static_cast<unsigned long>(rx.stats().bit_errors), static_cast<unsigned long>(bringup::ber_ppm(rx.stats())),
         static_cast<unsigned long>(rx.stats().lost), static_cast<unsigned long>(rx.stats().junk_bytes),
         static_cast<unsigned long>(rx.stats().other_frames));
  } else if (a.is(1, "echo")) {
    if (!ir_baud(a, 2)) return;
    std::uint32_t n = 100;
    (void)a.u32(3, n);
    bringup::IrCalRx rx;
    std::uint8_t f[bringup::kTestFrameBytes], b = 0;
    while (rp2040::IrUart::read_byte(b)) {
    }
    for (std::uint32_t i = 0; i < n; ++i) {
      bringup::make_test_frame(static_cast<std::uint16_t>(i), f);
      g_ir.send(f, sizeof(f));
      while (rp2040::IrUart::read_byte(b)) rx.feed(b);
    }
    sleep_ms(50);
    while (rp2040::IrUart::read_byte(b)) rx.feed(b);
    OUTF("sent %lu frames, own echo: %lu bytes, %lu whole frames (Key lifted for this test)",
         static_cast<unsigned long>(n), static_cast<unsigned long>(rx.stats().bytes),
         static_cast<unsigned long>(rx.stats().frames_ok));
  } else if (a.is(1, "rtt")) {
    // Round trip (5.5): Key runs "ir ack <baud> <s>". Time from the end of our
    // frame to a parsed ACK with the same seq.
    if (!ir_baud(a, 2)) return;
    std::uint32_t n = 1000;
    (void)a.u32(3, n);
    if (n > 2000U) n = 2000U;
    static std::uint16_t t_ms10[2000];  // 0.1 ms units
    std::uint32_t got = 0, timeouts = 0;
    vault::IrParser parser;
    vault::IrFrame fr{};
    std::uint8_t f[bringup::kTestFrameBytes], b = 0;
    for (std::uint32_t i = 0; i < n && !host_abort(); ++i) {
      bringup::make_test_frame(static_cast<std::uint16_t>(i), f);
      while (rp2040::IrUart::read_byte(b)) {
      }
      g_ir.send(f, sizeof(f));
      const std::uint64_t t0 = time_us_64();
      bool acked = false;
      while (!acked && time_us_64() - t0 < 500000U) {
        while (rp2040::IrUart::read_byte(b)) {
          if (parser.feed(b, fr) && fr.type == proto::IrFrameType::kAck && fr.seq == static_cast<std::uint16_t>(i)) {
            acked = true;
          }
        }
      }
      if (acked) {
        const std::uint64_t dt = (time_us_64() - t0) / 100U;
        t_ms10[got++] = static_cast<std::uint16_t>(dt > 0xFFFFU ? 0xFFFFU : dt);
      } else {
        ++timeouts;
      }
    }
    if (got == 0U) {
      OUTF("no ACKs (%lu timeouts). Is the Key running 'ir ack %lu 60'?", static_cast<unsigned long>(timeouts),
           static_cast<unsigned long>(g_ir_baud));
      return;
    }
    // Insertion sort is fine for <= 2000 samples.
    for (std::uint32_t i = 1; i < got; ++i) {
      const std::uint16_t v = t_ms10[i];
      std::uint32_t j = i;
      while (j > 0U && t_ms10[j - 1U] > v) {
        t_ms10[j] = t_ms10[j - 1U];
        --j;
      }
      t_ms10[j] = v;
    }
    OUTF("%lu rounds, %lu timeouts: ACK after min %u.%u / median %u.%u / max %u.%u ms (restore_retry_ms is %lu)",
         static_cast<unsigned long>(got), static_cast<unsigned long>(timeouts), t_ms10[0] / 10U, t_ms10[0] % 10U,
         t_ms10[got / 2U] / 10U, t_ms10[got / 2U] % 10U, t_ms10[got - 1U] / 10U, t_ms10[got - 1U] % 10U,
         static_cast<unsigned long>(ir::tuning().restore_retry_ms));
  } else {
    out("ir tx square|prbs <baud> <s> | rx <baud> <s> | idle <s> | echo <baud> <n> | rtt <baud> <n>");
  }
}

void c_tune(const Args& a) {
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
    {"selftest", ": run all non-destructive checks (also runs at power-up)", c_selftest},
    {"info", ": board, flash, boot result", c_info},
    {"led", "<0|1>: LED_D", c_led},
    {"btn", "[s]: show buttons and SD card detect live", c_btn},
    {"i2c", ": scan I2C0 (expect 3C and 52, or 51 with the PCF8563 adapter)", c_i2c},
    {"rtc", "[set <unix>|fix|clkout <0|1>]: clock chip (RV-3028: trickle must be OFF; or PCF8563 adapter)", c_rtc},
    {"oled", ": init + text", c_oled},
    {"flash", "[test [force]]: QSPI JEDEC id / erase-program-verify", c_flash},
    {"sd", "[test|bench <KB>]: list / write-read-verify KNDTEST.BIN", c_sd},
    {"ir", "...: IR calibration (type ir for the list)", c_ir},
    {"tune", "[<name> <value>]: IR timing (knd/ir_tuning.hpp)", c_tune},
};
}  // namespace

int main() {
  gpio_init(board::kPinLedN);
  gpio_put(board::kPinLedN, true);  // off (active LOW)
  gpio_set_dir(board::kPinLedN, GPIO_OUT);
#if defined(KND_DOCK_PICO)
  gpio_init(board::kPinPicoLed);
  gpio_set_dir(board::kPinPicoLed, GPIO_OUT);
  gpio_put(board::kPinPicoLed, true);
#endif
  for (unsigned pin : {board::kPinBtnRestore, board::kPinBtnUsbMsc}) {
    gpio_init(pin);
    gpio_set_dir(pin, GPIO_IN);
    gpio_pull_up(pin);
  }
  stdio_init_all();
  g_ir.init();
  g_i2c.init();
  g_sd.init();
  rp2040::set_fat_clock(&g_rtc);

  const bool pass = selftest();
  led(pass);  // LED_D steady on = self-test passed, blinking = failed

  static bringup::Shell shell(kCmds, sizeof(kCmds) / sizeof(kCmds[0]), out);
  bool was_connected = false;
  for (;;) {
    // Print the banner and the boot result when a terminal connects.
    const bool conn = stdio_usb_connected();
    if (conn && !was_connected) {
      sleep_ms(100);
      OUTF("=== KEY_N_DOCK dock_bringup (%s) === boot selftest: %s. Type help.", kBoard, g_boot_result);
    }
    was_connected = conn;
    const int c = getchar_timeout_us(1000);
    if (c >= 0) (void)shell.feed(static_cast<char>(c));
    if (!pass) led((now_ms() / 250U) % 2U == 0U);
  }
}
