// Host tests for the shared chip drivers (knd/drivers/) against simulated
// I2C chips. These check framing, register sequences and the safety rules
// (Dock never enables the RV-3028 trickle charger, factory EEOffset bit kept),
// not the silicon itself; that is the Rev A bring-up (#6).

#include <cstdint>
#include <cstring>
#include <vector>

#include "check.hpp"
#include "knd/drivers/atecc608.hpp"
#include "knd/drivers/rv3028.hpp"
#include "knd/drivers/ssd1306.hpp"
#include "knd/vault/crypto.hpp"

using knd::drv::Atecc608;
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

  SimRv3028() {
    regs[Rv3028::kRegId] = 0x30;
    regs[Rv3028::kRegStatus] = Rv3028::kStatusPorf;  // first power-up
    regs[Rv3028::kRegEeBackup] = eeprom_backup;
    regs[Rv3028::kRegEeClkout] = eeprom_clkout;
  }
  void write_reg(std::uint8_t r, std::uint8_t v) {
    if (r == Rv3028::kRegStatus) {
      regs[r] = static_cast<std::uint8_t>((regs[r] & Rv3028::kStatusEeBusy) | (v & ~Rv3028::kStatusEeBusy));
      return;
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
      if (n == 0U) return true;
      for (std::size_t i = 1; i < n; ++i) rtc.write_reg(static_cast<std::uint8_t>(d[0] + i - 1U), d[i]);
      return true;
    }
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
    if (addr != Rv3028::kAddr || wn != 1U) return false;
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
  test_atecc();
  test_ssd1306();
  return check::finish("shared_test_drivers");
}
