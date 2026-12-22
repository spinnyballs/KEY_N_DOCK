// nRF52840 Comms core (firmware/comms) fed by the Vault's real CommsLink
// encoder (firmware/vault), plus framing edge cases and random-byte fuzzing.
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "check.hpp"
#include "knd/protocols.hpp"
#include "knd/vault/board_rev_a.hpp"
#include "knd/vault/comms_link.hpp"
#include "knd_comms/comms_core.h"
#include "sim_hal.hpp"
#include "sim_io.hpp"

using knd::proto::HidKeystroke;
using knd::vault::CommsLink;
using knd::vault::Status;

namespace {

// Fake Zephyr glue: records what the core asked for.
struct Glue {
  bool usb = false;
  bool secure = false;
  int busy_every = 0;  // >0: every Nth hid_key returns BUSY
  int start_rc = KND_OK, pair_rc = KND_OK, usb_rc = KND_OK, wipe_rc = KND_OK;
  int calls = 0;
  int ble_starts = 0, usb_starts = 0, wipes = 0;
  int pair_slot = -1;
  std::string passkey;
  int last_ble_slot = -1;
  std::vector<std::pair<std::uint8_t, std::uint8_t>> typed;
  std::vector<bool> typed_usb;
  std::vector<knd_led_t> leds;

  knd_comms_ops ops() {
    knd_comms_ops o{};
    o.ctx = this;
    o.usb_ready = [](void* c) { return static_cast<Glue*>(c)->usb; };
    o.ble_secure = [](void* c) { return static_cast<Glue*>(c)->secure; };
    o.ble_start = [](void* c, std::uint8_t s) {
      auto* g = static_cast<Glue*>(c);
      ++g->ble_starts;
      g->last_ble_slot = s;
      return g->start_rc;
    };
    o.ble_pair = [](void* c, std::uint8_t s, const char pk[6]) {
      auto* g = static_cast<Glue*>(c);
      g->pair_slot = s;
      g->passkey.assign(pk, 6);
      return g->pair_rc;
    };
    o.usb_start = [](void* c) {
      ++static_cast<Glue*>(c)->usb_starts;
      return static_cast<Glue*>(c)->usb_rc;
    };
    o.hid_key = [](void* c, bool usb, std::uint8_t m, std::uint8_t k) {
      auto* g = static_cast<Glue*>(c);
      ++g->calls;
      if (g->busy_every > 0 && g->calls % g->busy_every == 0) return KND_BUSY;
      if (!(usb ? g->usb : g->secure)) {
        CHECK(false);  // the core must never type over an unready link
        return KND_ERR;
      }
      g->typed.emplace_back(m, k);
      g->typed_usb.push_back(usb);
      return KND_OK;
    };
    o.wipe_bonds = [](void* c) {
      ++static_cast<Glue*>(c)->wipes;
      return static_cast<Glue*>(c)->wipe_rc;
    };
    o.led = [](void* c, knd_led_t s) { static_cast<Glue*>(c)->leds.push_back(s); };
    return o;
  }
};

// Vault side: real CommsLink writing into a SimUart.
struct Vault {
  sim::SimGpio gpio;
  sim::SimClock clock;
  sim::SimUart uart{clock, gpio};
  CommsLink link{gpio, uart, clock,
                 {knd::board::kVaultTx, knd::board::kCommsEn, knd::board::kUsbEn, knd::board::kAfUsart1}};
  std::size_t sent = 0;
  Vault() {
    knd::board::apply_safe_pin_state(gpio);
    gpio.armed = true;
  }
};

struct Rig {
  Vault v;
  Glue g;
  knd_comms c{};
  std::uint32_t now = 0;
  Rig() {
    const knd_comms_ops o = g.ops();
    knd_comms_init(&c, &o);
  }
  // Moves the UART bytes the Vault wrote into the Comms ISR, then polls.
  void pump(std::uint32_t ms = 1) {
    // The main loop polls about once per ms (~11 bytes at 115200 baud).
    for (; v.sent < v.uart.bytes.size(); ++v.sent) {
      knd_comms_rx_isr(&c, v.uart.bytes[v.sent]);
      if (v.sent % 16U == 15U) knd_comms_poll(&c, now);
    }
    now += ms;
    knd_comms_poll(&c, now);
  }
  void raw(const std::vector<std::uint8_t>& b) {
    for (auto x : b) knd_comms_rx_isr(&c, x);
  }
};

std::vector<std::uint8_t> frame(std::uint8_t cmd, const std::vector<std::uint8_t>& p) {
  std::vector<std::uint8_t> f = {0xA5, 0x5A, cmd, static_cast<std::uint8_t>(p.size())};
  f.insert(f.end(), p.begin(), p.end());
  const std::uint16_t crc = knd::proto::crc16_ccitt(f.data() + 2, f.size() - 2);
  f.push_back(static_cast<std::uint8_t>(crc));
  f.push_back(static_cast<std::uint8_t>(crc >> 8));
  return f;
}

bool all_zero(const volatile std::uint8_t* p, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    if (p[i] != 0) return false;
  }
  return true;
}
bool all_zero(const std::uint8_t* p, std::size_t n) {
  return all_zero(static_cast<const volatile std::uint8_t*>(p), n);
}

std::vector<HidKeystroke> keys_for(const char* s) {
  std::vector<HidKeystroke> k;
  for (; *s; ++s) {
    HidKeystroke h{};
    CHECK(knd::vault::ascii_to_hid_us(*s, h));
    k.push_back(h);
  }
  return k;
}

void crc_matches_shared_header() {
  std::mt19937 r(1);
  for (int n = 0; n < 300; ++n) {
    std::vector<std::uint8_t> d(static_cast<std::size_t>(r() % 250));
    for (auto& x : d) x = static_cast<std::uint8_t>(r());
    CHECK_EQ(knd_crc16_ccitt(d.data(), d.size()), knd::proto::crc16_ccitt(d.data(), d.size()));
  }
  CHECK_EQ(knd_crc16_ccitt(reinterpret_cast<const std::uint8_t*>("123456789"), 9), 0x29B1);
  CHECK_EQ(KND_UART_MAX_PAYLOAD, knd::proto::kUartMaxPayload);
  CHECK_EQ(KND_WIPE_BONDS_MAGIC, knd::proto::kWipeBondsMagic);
  CHECK_EQ(KND_CMD_TYPE_HID, static_cast<unsigned>(knd::proto::CommsCmd::kTypeHid));
  CHECK_EQ(KND_CMD_WIPE_BONDS, static_cast<unsigned>(knd::proto::CommsCmd::kWipeBonds));
  CHECK_EQ(KND_CMD_PAIR, static_cast<unsigned>(knd::proto::CommsCmd::kPair));
}

void ble_waits_for_secure_link() {
  Rig r;
  r.v.link.power_up(false);
  CHECK(r.v.link.mode_ble(2) == Status::kOk);
  // 300 keys: three TYPE_HID frames (119 + 119 + 62), paced by the Vault.
  std::string text;
  for (int i = 0; i < 300; ++i) text += static_cast<char>('a' + i % 26);
  const auto keys = keys_for(text.c_str());
  CHECK(r.v.link.type_keys(keys.data(), keys.size()) == Status::kOk);
  r.pump();
  CHECK_EQ(r.g.ble_starts, 1);
  CHECK_EQ(r.g.last_ble_slot, 2);
  CHECK_EQ(r.c.stats.frames_ok, 4U);
  // The queue holds 256 keys, so the third frame does not fit. It is dropped
  // whole: a frame is an entry, and half a password must never be typed.
  CHECK_EQ(knd_comms_pending(&r.c), 238U);
  CHECK_EQ(r.c.stats.keys_wiped, 62U);
  CHECK(r.g.typed.empty());  // link not secure yet: nothing typed
  r.pump(1000);
  CHECK(r.g.typed.empty());
  r.g.secure = true;  // bonded host reconnected with LESC L4
  r.pump();
  CHECK_EQ(r.g.typed.size(), 238U);
  for (std::size_t i = 0; i < r.g.typed.size(); ++i) {
    CHECK_EQ(r.g.typed[i].first, keys[i].modifier);
    CHECK_EQ(r.g.typed[i].second, keys[i].keycode);
    CHECK(!r.g.typed_usb[i]);
  }
  // Nothing of the keystrokes is left in RAM.
  CHECK(all_zero(r.c.ring, sizeof(r.c.ring)));
  CHECK(all_zero(r.c.payload, sizeof(r.c.payload)));
  CHECK(all_zero(r.c.q_key, sizeof(r.c.q_key)));
  CHECK(all_zero(r.c.q_mod, sizeof(r.c.q_mod)));
  CHECK_EQ(r.c.stats.crc_errors, 0U);
}

void queued_keys_expire() {
  Rig r;
  r.v.link.power_up(false);
  CHECK(r.v.link.mode_ble(0) == Status::kOk);
  const auto keys = keys_for("hunter2");
  CHECK(r.v.link.type_keys(keys.data(), keys.size()) == Status::kOk);
  r.pump();
  CHECK_EQ(knd_comms_pending(&r.c), 7U);
  r.pump(KND_COMMS_HOLD_MS - 10);
  CHECK_EQ(knd_comms_pending(&r.c), 7U);
  r.pump(20);
  CHECK_EQ(knd_comms_pending(&r.c), 0U);
  CHECK_EQ(r.c.stats.keys_wiped, 7U);
  CHECK(r.g.leds.back() == KND_LED_ERROR);
  r.g.secure = true;  // too late: nothing is typed
  r.pump();
  CHECK(r.g.typed.empty());
  CHECK(all_zero(r.c.q_key, sizeof(r.c.q_key)));
}

void usb_mode_and_entry() {
  Rig r;
  r.v.link.power_up(true);
  CHECK(r.v.link.mode_usb() == Status::kOk);
  knd::vault::EntryPlaintext e{};
  e.entry_flags = knd::vault::kFlagOccupied | knd::vault::kFlagTypeUsername | knd::vault::kFlagAppendEnter;
  std::strcpy(e.label, "mail");
  e.username[0] = 0xFF;
  e.username[1] = 0;
  std::strcpy(e.password, "Pa$$ w0rd!");
  CHECK(r.v.link.type_entry(e, "me@x.io") == Status::kOk);
  r.pump();
  CHECK_EQ(r.g.usb_starts, 1);
  CHECK(r.g.typed.empty());
  r.g.usb = true;  // host enumerated the HID keyboard
  r.pump();
  // me@x.io TAB Pa$$ w0rd! ENTER
  CHECK_EQ(r.g.typed.size(), 7U + 1U + 10U + 1U);
  for (bool u : r.g.typed_usb) CHECK(u);
  HidKeystroke at{};
  CHECK(knd::vault::ascii_to_hid_us('@', at));
  CHECK_EQ(r.g.typed[2].second, at.keycode);
  CHECK_EQ(r.g.typed[2].first, at.modifier);
}

// The longest entry (47 + TAB + 28 + ENTER = 77 keys), typed twice in a row.
void longest_entry_twice() {
  const std::string mail = "firstname.lastname+orders@mail.example-shop.org";
  const std::string pass = "Aa1!Bb2@Cc3#Dd4$Ee5%Ff6^Gg7&";
  knd::vault::EntryPlaintext e{};
  e.entry_flags = knd::vault::kFlagOccupied | knd::vault::kFlagTypeUsername | knd::vault::kFlagAppendEnter;
  CHECK_EQ(pass.size(), sizeof(e.password));
  std::memcpy(e.password, pass.data(), sizeof(e.password));
  const std::string once = mail + "\t" + pass + "\n";
  CHECK_EQ(once.size(), 77U);
  const auto want = keys_for((once + once).c_str());

  const auto check_all_typed = [&](const Rig& r) {
    CHECK_EQ(r.g.typed.size(), want.size());
    for (std::size_t i = 0; i < want.size() && i < r.g.typed.size(); ++i) {
      CHECK_EQ(r.g.typed[i].first, want[i].modifier);
      CHECK_EQ(r.g.typed[i].second, want[i].keycode);
    }
    CHECK_EQ(r.c.stats.frames_ok, 3U);  // MODE_* and one frame per entry
    CHECK_EQ(r.c.stats.keys_typed, 154U);
    CHECK_EQ(r.c.stats.keys_wiped, 0U);
    CHECK_EQ(r.c.stats.ring_overflows, 0U);
    CHECK_EQ(r.c.stats.crc_errors, 0U);
    CHECK_EQ(r.c.stats.bad_length, 0U);
    CHECK(all_zero(r.c.ring, sizeof(r.c.ring)));
    CHECK(all_zero(r.c.payload, sizeof(r.c.payload)));
    CHECK(all_zero(r.c.q_key, sizeof(r.c.q_key)));
    CHECK(all_zero(r.c.q_mod, sizeof(r.c.q_mod)));
  };

  {  // USB is up, the host takes a key only now and then.
    Rig r;
    r.g.usb = true;
    r.g.busy_every = 2;
    r.v.link.power_up(true);
    CHECK(r.v.link.mode_usb() == Status::kOk);
    CHECK(r.v.link.type_entry(e, mail.c_str()) == Status::kOk);
    r.pump();
    CHECK(r.v.link.type_entry(e, mail.c_str()) == Status::kOk);  // first one still being typed
    CHECK(knd_comms_pending(&r.c) > 0U);
    for (int i = 0; i < 300 && r.g.typed.size() < want.size(); ++i) r.pump();
    check_all_typed(r);
  }
  {  // Worst case: the Comms main loop does not run at all until both entries
     // are in the UART ring, and the BLE host is not connected yet either.
    Rig r;
    r.v.link.power_up(false);
    CHECK(r.v.link.mode_ble(0) == Status::kOk);
    CHECK(r.v.link.type_entry(e, mail.c_str()) == Status::kOk);
    CHECK(r.v.link.type_entry(e, mail.c_str()) == Status::kOk);
    CHECK_EQ(r.v.uart.bytes.size(), 7U + 2U * 161U);  // the ring holds 511
    r.raw(r.v.uart.bytes);
    r.v.sent = r.v.uart.bytes.size();
    r.pump();
    CHECK_EQ(knd_comms_pending(&r.c), 154U);  // the queue holds 256
    CHECK(r.g.typed.empty());
    r.pump(KND_COMMS_HOLD_MS - 10U);
    r.g.secure = true;
    r.pump();
    check_all_typed(r);
  }
}

void refused_and_bad_frames() {
  Rig r;
  // No output chosen yet: keys are refused, not held.
  r.raw(frame(KND_CMD_TYPE_HID, {1, 0, 0x04}));
  r.now += 1;
  knd_comms_poll(&r.c, r.now);
  CHECK_EQ(knd_comms_pending(&r.c), 0U);
  CHECK_EQ(r.c.stats.keys_wiped, 1U);
  // Wrong lengths / values.
  r.raw(frame(KND_CMD_TYPE_HID, {2, 0, 0x04}));          // count says 2, has 1
  r.raw(frame(KND_CMD_TYPE_HID, {0}));                   // empty
  r.raw(frame(KND_CMD_MODE_BLE, {4}));                   // slot 4 doesn't exist
  r.raw(frame(KND_CMD_MODE_USB, {0}));                   // must be empty
  r.raw(frame(KND_CMD_PAIR, {1, '1', '2', '3', 'x', '5', '6'}));
  r.raw(frame(KND_CMD_WIPE_BONDS, {0xEF, 0xBE, 0xAD, 0xDF}));  // wrong magic
  r.raw(frame(KND_CMD_PING, {1, 2, 3}));
  r.raw(frame(0x7E, {}));                                // unknown command
  r.now += 1;
  knd_comms_poll(&r.c, r.now);
  CHECK_EQ(r.c.stats.bad_length, 7U);
  CHECK_EQ(r.c.stats.bad_command, 1U);
  CHECK_EQ(r.c.stats.frames_ok, 0U);
  CHECK_EQ(r.g.wipes, 0);
  CHECK_EQ(r.g.pair_slot, -1);
  // LEN > 240 resyncs and the next good frame still parses.
  std::vector<std::uint8_t> junk = {0xA5, 0x5A, 0x20, 0xF1, 0x00};
  r.raw(junk);
  r.raw(frame(KND_CMD_PING, {1, 2, 3, 4}));
  // A flipped bit = CRC error, frame dropped.
  auto bad = frame(KND_CMD_WIPE_BONDS, {0xEF, 0xBE, 0xAD, 0xDE});
  bad[5] ^= 0x10;
  r.raw(bad);
  // Sync bytes inside noise: A5 A5 5A still syncs.
  r.raw({0x00, 0xA5});
  r.raw(frame(KND_CMD_PING, {9, 9, 9, 9}));
  r.now += 1;
  knd_comms_poll(&r.c, r.now);
  CHECK_EQ(r.c.stats.frames_ok, 2U);
  CHECK_EQ(r.c.stats.crc_errors, 1U);
  CHECK_EQ(r.g.wipes, 0);
}

void pair_and_wipe() {
  Rig r;
  r.v.link.power_up(false);
  CHECK(r.v.link.pair(3, "042917") == Status::kOk);
  r.pump();
  CHECK_EQ(r.g.pair_slot, 3);
  CHECK(r.g.passkey == "042917");
  CHECK(r.g.leds.back() == KND_LED_BLE_PAIRING);
  CHECK(all_zero(r.c.payload, sizeof(r.c.payload)));
  // Keys queued for the pairing host, then WIPE_BONDS: queue wiped, bonds erased.
  const auto keys = keys_for("abc");
  CHECK(r.v.link.type_keys(keys.data(), keys.size()) == Status::kOk);
  CHECK(r.v.link.wipe_bonds() == Status::kOk);
  r.pump();
  CHECK_EQ(r.g.wipes, 1);
  CHECK_EQ(knd_comms_pending(&r.c), 0U);
  CHECK(r.c.mode == KND_MODE_NONE);
  r.g.secure = true;
  r.pump();
  CHECK(r.g.typed.empty());
}

// A mode the radio can't start (slot without a bond, stack not running) must
// show the error LED and never hold keys for a link that won't come.
void refused_modes() {
  Rig r;
  const auto keys = keys_for("abc");
  r.v.link.power_up(false);
  CHECK(r.v.link.mode_ble(1) == Status::kOk);
  CHECK(r.v.link.type_keys(keys.data(), keys.size()) == Status::kOk);
  r.pump();
  CHECK_EQ(knd_comms_pending(&r.c), 3U);
  r.g.start_rc = KND_ERR;  // the same slot again, but its bond is gone
  CHECK(r.v.link.mode_ble(1) == Status::kOk);
  r.pump();
  CHECK_EQ(knd_comms_pending(&r.c), 0U);
  CHECK_EQ(r.c.stats.keys_wiped, 3U);
  CHECK(all_zero(r.c.q_key, sizeof(r.c.q_key)));
  CHECK(r.c.mode == KND_MODE_NONE);
  CHECK(r.g.leds.back() == KND_LED_ERROR);
  // What the Vault really sends: the keys right behind the mode.
  CHECK(r.v.link.mode_ble(2) == Status::kOk);
  CHECK(r.v.link.type_keys(keys.data(), keys.size()) == Status::kOk);
  r.g.secure = true;
  r.pump();
  CHECK_EQ(r.c.stats.keys_wiped, 6U);
  CHECK(r.g.typed.empty());
  CHECK(r.g.leds.back() == KND_LED_ERROR);

  r.g.pair_rc = KND_ERR;
  CHECK(r.v.link.pair(0, "123456") == Status::kOk);
  r.pump();
  CHECK(r.c.mode == KND_MODE_NONE);
  CHECK(r.g.leds.back() == KND_LED_ERROR);
  r.g.usb_rc = KND_ERR;
  CHECK(r.v.link.mode_usb() == Status::kOk);
  r.pump();
  CHECK(r.c.mode == KND_MODE_NONE);
  CHECK(r.g.leds.back() == KND_LED_ERROR);
  r.g.wipe_rc = KND_ERR;  // some bonds may still be in flash
  CHECK(r.v.link.wipe_bonds() == Status::kOk);
  r.pump();
  CHECK_EQ(r.g.wipes, 1);
  CHECK(r.g.leds.back() == KND_LED_ERROR);
  // A mode that works brings it back.
  r.g.start_rc = KND_OK;
  CHECK(r.v.link.mode_ble(1) == Status::kOk);
  CHECK(r.v.link.type_keys(keys.data(), keys.size()) == Status::kOk);
  r.pump();
  CHECK_EQ(r.g.typed.size(), 3U);
}

// The pairing window closed on its own (wrong code, time limit).
void link_closed_by_the_glue() {
  Rig r;
  const auto keys = keys_for("abc");
  r.v.link.power_up(false);
  CHECK(r.v.link.pair(3, "042917") == Status::kOk);
  CHECK(r.v.link.type_keys(keys.data(), keys.size()) == Status::kOk);
  r.pump();
  CHECK_EQ(knd_comms_pending(&r.c), 3U);
  knd_comms_ble_closed(&r.c);
  CHECK_EQ(knd_comms_pending(&r.c), 0U);
  CHECK_EQ(r.c.stats.keys_wiped, 3U);
  CHECK(r.c.mode == KND_MODE_NONE);
  CHECK(r.g.leds.back() == KND_LED_ERROR);
  // Old Bluetooth news doesn't touch USB.
  r.g.usb = true;
  CHECK(r.v.link.mode_usb() == Status::kOk);
  r.pump();
  const std::size_t leds = r.g.leds.size();
  knd_comms_ble_closed(&r.c);
  CHECK(r.c.mode == KND_MODE_USB);
  CHECK_EQ(r.g.leds.size(), leds);
}

void busy_and_mode_switch() {
  Rig r;
  r.g.secure = true;
  r.g.busy_every = 3;  // BLE notification queue full now and then
  r.v.link.power_up(false);
  CHECK(r.v.link.mode_ble(1) == Status::kOk);
  const auto keys = keys_for("correct horse battery staple");
  CHECK(r.v.link.type_keys(keys.data(), keys.size()) == Status::kOk);
  for (int i = 0; i < 100 && r.g.typed.size() < keys.size(); ++i) r.pump();
  CHECK_EQ(r.g.typed.size(), keys.size());
  for (std::size_t i = 0; i < keys.size() && i < r.g.typed.size(); ++i) CHECK_EQ(r.g.typed[i].second, keys[i].keycode);
  // Keys for slot 1 never go to slot 2 after a switch.
  r.g.secure = false;
  r.g.typed.clear();
  CHECK(r.v.link.type_keys(keys.data(), 5) == Status::kOk);
  CHECK(r.v.link.mode_ble(2) == Status::kOk);
  r.pump();
  CHECK_EQ(knd_comms_pending(&r.c), 0U);
  r.g.secure = true;
  r.pump();
  CHECK(r.g.typed.empty());
}

void ring_overflow() {
  Rig r;
  // 600 bytes without a poll: the ring (511 usable) overflows.
  std::vector<std::uint8_t> big;
  for (int i = 0; i < 4; ++i) {
    auto f = frame(KND_CMD_PING, {static_cast<std::uint8_t>(i), 0, 0, 0});
    big.insert(big.end(), f.begin(), f.end());
  }
  std::vector<std::uint8_t> filler(560, 0x00);
  big.insert(big.end(), filler.begin(), filler.end());
  r.raw(big);
  r.now += 1;
  knd_comms_poll(&r.c, r.now);
  CHECK_EQ(r.c.stats.ring_overflows, 1U);
  CHECK_EQ(r.c.stats.frames_ok, 4U);
  r.raw(frame(KND_CMD_PING, {7, 7, 7, 7}));
  r.now += 1;
  knd_comms_poll(&r.c, r.now);
  CHECK_EQ(r.c.stats.frames_ok, 5U);
}

void fuzz() {
  // Random bytes and corrupted real frames. ASan/UBSan catch memory errors;
  // the glue's CHECK catches any key typed over an unready link.
  std::mt19937 rng(42);
  Rig r;
  r.g.secure = false;
  std::vector<std::vector<std::uint8_t>> good = {
      frame(KND_CMD_MODE_BLE, {1}),          frame(KND_CMD_TYPE_HID, {2, 0, 4, 2, 5}),
      frame(KND_CMD_PING, {1, 2, 3, 4}),     frame(KND_CMD_PAIR, {0, '1', '2', '3', '4', '5', '6'}),
      frame(KND_CMD_MODE_USB, {}),           frame(KND_CMD_WIPE_BONDS, {0xEF, 0xBE, 0xAD, 0xDE}),
  };
  for (int round = 0; round < 200000; ++round) {
    const unsigned what = rng() % 4;
    if (what == 0) {
      for (unsigned i = 0, n = rng() % 64; i < n; ++i) knd_comms_rx_isr(&r.c, static_cast<std::uint8_t>(rng()));
    } else {
      auto f = good[rng() % good.size()];
      if (what == 1) f[rng() % f.size()] ^= static_cast<std::uint8_t>(1U << (rng() % 8));
      if (what == 2 && f.size() > 3) f.resize(rng() % f.size());
      r.raw(f);
    }
    if (rng() % 8 == 0) {
      r.now += rng() % 3000;
      knd_comms_poll(&r.c, r.now);
    }
  }
  r.now += KND_COMMS_HOLD_MS + 1;
  knd_comms_poll(&r.c, r.now);
  CHECK(r.g.typed.empty());
  CHECK(r.c.stats.frames_ok > 1000U);
  CHECK(r.c.stats.crc_errors > 1000U);
  std::printf("  fuzz: %u ok, %u crc, %u len, %u cmd, %u overflow, %u keys wiped\n", r.c.stats.frames_ok,
              r.c.stats.crc_errors, r.c.stats.bad_length, r.c.stats.bad_command, r.c.stats.ring_overflows,
              r.c.stats.keys_wiped);
}

}  // namespace

int main() {
  crc_matches_shared_header();
  ble_waits_for_secure_link();
  queued_keys_expire();
  usb_mode_and_entry();
  longest_entry_twice();
  refused_and_bad_frames();
  pair_and_wipe();
  refused_modes();
  link_closed_by_the_glue();
  busy_and_mode_switch();
  ring_overflow();
  fuzz();
  return check::finish("test_comms_core");
}
